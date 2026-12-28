// Included inside battle_entry. The method slots and calls use the selected 3.7.1 image.
extern "C" Memory *GAME_SUB(830ccdc0)(State &, addr_t, Memory *);
extern "C" Memory *GAME_SUB(82c04ff8)(State &, addr_t, Memory *);
extern "C" Memory *GAME_SUB(82eeceec)(State &, addr_t, Memory *);
extern "C" Memory *GAME_SUB(83249080)(State &, addr_t, Memory *);

static addr_t field(addr_t object, unsigned offset) {
    return object ? read<addr_t>(object + offset) : 0;
}
static addr_t itemAt(addr_t list, unsigned index) {
    if (!list || read<int32_t>(list + 0x18) <= int32_t(index)) return 0;
    const auto array = field(list, 0x10);
    if (!array || index >= read<addr_t>(array + 0x18)) return 0;
    return field(array, 0x20 + 8 * index);
}

// GetFormatter uses this class's static 95-entry dispatch
// table. Let IL2CPP build it once under the loading screen. Its initializer
// only indexes formatter types and does not need a live battle snapshot.
static void prepareFormatters() {
    const auto klass = field(field(GAME_PC(873d94c8), 0), 0);
    if (!klass) return;
    const auto name = read<const char *>(klass + 0x10);
    if (name && std::string_view(name) == "BattleProgressBinaryResolverGetFormatterHelper")
        threads->Run(GAME_PC(825c6fb0), {klass});
}

// The snapshot formatters also resolve the serializers for their fields
// on first use. Ask the configured MessagePack resolver for two per loading
// frame, without constructing a snapshot or touching the save or its pools.
static void prepareSnapshotField(addr_t slot) {
    const auto method = field(field(slot, 0), 0);
    if (!method) return;
    const auto name = read<const char *>(method + 0x10);
    if (!name || std::string_view(name) != "GetFormatterWithVerify") return;
    const auto options = threads->Run(GAME_PC(84180dbc), {0}); // MessagePackSerializer.DefaultOptions
    const auto resolver = field(options, 0x10);
    if (!resolver) return;
    // An optional lookup may fail before the game's resolver is installed.
    // Use the VM's exception boundary. The real lookup always runs at save.
    const auto invoke = modules->Symbol(handle, "il2cpp_runtime_invoke");
    addr_t exception = 0;
    if (invoke) threads->Run(invoke, {method, 0, addr_t(&resolver), addr_t(&exception)});
}

static void prepareSnapshotFields() {
    // Closed GetFormatterWithVerify<T> method slots used by Serialize in
    // TurnBattleSnapshot, ActorSnapshot, BattleSnapshot and the two skills.
    static constexpr addr_t slots[] = {
        GAME_PC(8729a240), GAME_PC(873c7a58), GAME_PC(8734ceb0), GAME_PC(872e9590),
        GAME_PC(8729f208), GAME_PC(87246620), GAME_PC(872c6660), GAME_PC(8726dd00),
        GAME_PC(873d52a8), GAME_PC(8730c250),
        GAME_PC(872f8e68), GAME_PC(872f77f0), GAME_PC(872cf878), GAME_PC(8740aae8),
        GAME_PC(87244960), GAME_PC(872e34a0),
        GAME_PC(87309ee0), GAME_PC(872f3f30), GAME_PC(87388930), GAME_PC(8735b760),
        GAME_PC(87378848), GAME_PC(872dbaa8),
        GAME_PC(873256b0), GAME_PC(87409c40), GAME_PC(873bbb50), GAME_PC(8737a940),
    };
    static size_t next;
    for (unsigned i = 0; i < 2 && next < std::size(slots); ++i) {
        prepareSnapshotField(slots[next++]);
        if (next == std::size(slots)) battle_cleanup::trace("snapshot-fields");
    }
}

// The sound factory gathers paths and starts every request in one call.
// The conductor owns the loader until the completion conductor runs.
static Memory *beginSound(State &s, addr_t pc, Memory *memory) {
    if (s.gpr.x30.qword == GAME_PC(82de985c) && GetCurrentThreadId() == owner &&
        active.sequence && active.sequence->count == 3 && active.first == 1 &&
        s.gpr.x19.qword == itemAt(active.list, 1) && s.gpr.x0.qword &&
        field(s.gpr.x19.qword, 0x50) == s.gpr.x0.qword) {
        active.source = s.gpr.x0.qword;
        s.gpr.pc.qword = s.gpr.x30.qword;
        return memory;
    }
    return GAME_SUB(830ccdc0)(s, pc, memory);
}

static Memory *startSound(State &s, Memory *memory) {
    const auto loader = field(s.gpr.x0.qword, 0x50);
    if (loader != active.source) {
        s.gpr.pc.qword = s.gpr.x30.qword;
        return memory;
    }
    s.gpr.x0.qword = loader;
    s.gpr.x1.qword = 0;
    soundLoader = active.loader;
    return GAME_SUB(830ccdc0)(s, GAME_PC(830ccdc0), memory);
}

static addr_t containerField(unsigned offset) {
    return field(threads->Run(GAME_PC(8327fd68), {0}), offset);
}

// OnStateBegin loops over the actors, then signals completion. Prepare
// whole timelines in order, leaving the tail and signal to that method.
static bool prepareActors() {
    const auto initializer = containerField(0x1c0);
    if (!initializer) return false;
    const auto klass = field(initializer, 0);
    const auto name = klass ? read<const char *>(klass + 0x10) : nullptr;
    if (!name || std::string_view(name) != "TurnBattleParameterActorInitializerDefault") return false;
    const auto list = threads->Run(GAME_PC(82c96f58), {0});
    if (!list || read<int32_t>(list + 0x18) != 5) return false;
    if (!active.completed) {
        active.source = initializer;
        active.collection = list;
    }
    if (active.source != initializer || active.collection != list || active.completed >= 3) return false;
    const unsigned end = active.completed ? 3 : 1;
    while (active.completed < end) {
        const auto actor = itemAt(list, active.completed);
        if (!actor) return false;
        threads->Run(GAME_PC(82c04ff8), {initializer, actor, 0});
        active.preparedActors[active.completed] = actor;
        ++active.completed;
    }
    active.repeat = true;
    return true;
}

static Memory *setupTimelines(State &s, addr_t pc, Memory *memory) {
    if (s.gpr.x30.qword == GAME_PC(833c5fac) && GetCurrentThreadId() == owner &&
        active.sequence && active.sequence->count == 7 && active.first == 1 &&
        s.gpr.x0.qword == active.source && s.gpr.x23.qword < active.completed &&
        s.gpr.x1.qword == active.preparedActors[s.gpr.x23.qword]) {
        s.gpr.pc.qword = s.gpr.x30.qword;
        return memory;
    }
    return GAME_SUB(82c04ff8)(s, pc, memory);
}

// MethodInfo slots of the first 39 Register<T> calls in
// CalculatorBattleComponentBase.RegisterBattleComponent, in call order.
// The 39th initializes the skill dispatcher and gets a frame of its own.
static constexpr addr_t registrationSlots[] = {
    0x873119c8, 0x87377428, 0x87343808, 0x872b0650, 0x873f2df8, 0x873ecbe8,
    0x87264e68, 0x873f92b0, 0x872d3fd8, 0x8733d7a8, 0x872d4710, 0x872c7a18,
    0x872c1970, 0x873ecb70, 0x873ce318, 0x873a6c48, 0x87306fc8, 0x87376958,
    0x873f6360, 0x872b4750, 0x873d4030, 0x87252128, 0x873e2e18, 0x87265738,
    0x873dd7c0, 0x87322cd8, 0x87322f40, 0x87265620, 0x8729ad88, 0x872ea828,
    0x872654e8, 0x872a5fa0, 0x8738c028, 0x8736f178, 0x87386358, 0x87269188,
    0x87273e58, 0x87317130, 0x87393500,
};

static addr_t methodAt(unsigned i) {
    return field(field(registrationSlots[i], 0), 0);
}
static addr_t kernelComponents(addr_t calculator) {
    return field(field(field(calculator, 0x18), 0x38), 0x10);
}
static bool registering() {
    return active.sequence && active.sequence->count == 10 && active.first == 4;
}

// The guest owns every created component through KernelBattleComponent.
// Return the same object for the already executed prefix when the original
// method wires up its results. No guest pointer is kept alive by the host.
static Memory *registerOne(State &s, addr_t pc, Memory *memory) {
    const auto caller = s.gpr.x30.qword;
    if (caller >= GAME_PC(832490e0) && caller <= GAME_PC(832493e8) &&
        GetCurrentThreadId() == owner && registering() && s.gpr.x0.qword == active.source &&
        active.completed && kernelComponents(s.gpr.x0.qword) == active.collection) {
        for (unsigned i = 0; i < active.completed; ++i) {
            if (methodAt(i) != s.gpr.x1.qword) continue;
            const auto component = itemAt(active.collection, active.base + i);
            if (!component) break;
            s.gpr.x0.qword = component;
            s.gpr.pc.qword = caller;
            return memory;
        }
    }
    return GAME_SUB(82eeceec)(s, pc, memory);
}

static Memory *advanceRegistration(State &s, Memory *memory) {
    const auto calculator = s.gpr.x0.qword;
    const auto list = kernelComponents(calculator);
    if (active.source == calculator && list && list == active.collection &&
        read<uint32_t>(list + 0x18) == active.base + active.completed &&
        active.completed < std::size(registrationSlots)) {
        const unsigned end = active.completed < 16 ? 16 : active.completed < 30 ? 30 :
                             active.completed < 38 ? 38 : 39;
        while (active.completed < end) {
            const auto method = methodAt(active.completed);
            const auto component = threads->Run(GAME_PC(82eeceec), {calculator, method});
            if (!component || itemAt(list, active.base + active.completed) != component) break;
            ++active.completed;
        }
        if (active.completed == end) {
            active.repeat = true;
            s.gpr.pc.qword = s.gpr.x30.qword;
            return memory;
        }
    }
    return GAME_SUB(83249080)(s, GAME_PC(83249080), memory);
}

static Memory *resumeRegistration(State &s, Memory *memory) {
    const auto calculator = containerField(0x1b0);
    if (!calculator || calculator != active.source) {
        s.gpr.pc.qword = s.gpr.x30.qword;
        return memory;
    }
    s.gpr.x0.qword = calculator;
    s.gpr.x1.qword = 0;
    return advanceRegistration(s, memory);
}

static Memory *registerComponents(State &s, addr_t pc, Memory *memory) {
    if (GetCurrentThreadId() != owner || !registering() || s.gpr.x30.qword != GAME_PC(83a0643c))
        return GAME_SUB(83249080)(s, pc, memory);
    const auto calculator = s.gpr.x0.qword;
    const auto list = kernelComponents(calculator);
    if (!list || calculator != containerField(0x1b0)) return GAME_SUB(83249080)(s, pc, memory);
    constexpr MetadataIndex registration{0x04b2d, 0x04a8c}; // same list as the guest prologue
    threads->Run(GAME_PC(825c6f04), {registration.index()});
    for (unsigned i = 0; i < std::size(registrationSlots); ++i)
        if (!methodAt(i)) return GAME_SUB(83249080)(s, pc, memory);
    active.source = calculator;
    active.collection = list;
    active.base = read<uint32_t>(list + 0x18);
    return advanceRegistration(s, memory);
}

// CreateActorMoverForAllActor starts five asynchronous prefab requests.
// Starting them together also deserializes their movement graphs together.
// Keep the first request and release at most one more per node update.
// The four arguments are managed objects, including a completion delegate.
extern "C" Memory *GAME_SUB(833cd744)(State &, addr_t, Memory *);
struct MoverRequest {
    uint32_t handles[4]{};
};
struct MoverQueue {
    addr_t loader, conductor;
    unsigned size, sent, waiting;
    MoverRequest requests[4];
};
static MoverQueue movers{};

static void release(MoverRequest &request) {
    for (auto &root : request.handles) {
        if (root) threads->Run(modules->Symbol(handle, "il2cpp_gchandle_free"), {root});
        root = 0;
    }
}

static void cancelMovers() {
    for (auto &request : movers.requests) release(request);
    movers = {};
}

static Memory *requestMover(State &s, addr_t pc, Memory *memory) {
    const auto conductor = s.gpr.x0.qword;
    if (s.gpr.x30.qword != GAME_PC(833cd650) || GetCurrentThreadId() != owner || (!enteringBattle() && !laterWave()) ||
        !conductor || !s.gpr.x1.qword || !s.gpr.x2.qword || !s.gpr.x3.qword ||
        movers.size == std::size(movers.requests))
        return GAME_SUB(833cd744)(s, pc, memory);
    const auto requested = read<uint32_t>(conductor + 0x58);
    if (requested != movers.size + 1 || (movers.size && movers.conductor != conductor))
        return GAME_SUB(833cd744)(s, pc, memory);
    if (!movers.size) {
        const auto actors = threads->Run(GAME_PC(82c96f58), {0});
        if (!actors || read<int32_t>(actors + 0x18) != 5)
            return GAME_SUB(833cd744)(s, pc, memory);
        movers.conductor = conductor;
        movers.loader = battle_cleanup::defaultLoader;
    }

    auto &request = movers.requests[movers.size];
    const addr_t args[] = {conductor, s.gpr.x1.qword, s.gpr.x2.qword, s.gpr.x3.qword};
    for (unsigned i = 0; i < std::size(args); ++i) {
        request.handles[i] = uint32_t(threads->Run(modules->Symbol(handle, "il2cpp_gchandle_new"), {args[i], 0}));
        if (!request.handles[i]) {
            release(request);
            return GAME_SUB(833cd744)(s, pc, memory);
        }
    }
    ++movers.size;
    // OnCreateActorMover transitions when completed (+5c) equals requested
    // (+58). Count the queued request now to keep the first completion
    // from advancing the state before the other actors exist.
    s.gpr.pc.qword = s.gpr.x30.qword;
    return __remill_write_memory_32(memory, conductor + 0x58, requested + 1);
}

static Memory *serveMover(State &s, Memory *memory) {
    if (!movers.size || !s.gpr.x0.qword) return memory;
    if (movers.loader != battle_cleanup::defaultLoader || battle_cleanup::inBigHunt) {
        cancelMovers();
        return memory;
    }
    const auto conductor = itemAt(field(s.gpr.x0.qword, 0x48), 0);
    if (!conductor || conductor != movers.conductor) return memory;
    // Wait briefly for the initial prefab. A missing asset must not leave
    // the rest of the requests waiting indefinitely.
    if (!read<uint32_t>(conductor + 0x5c) && movers.waiting++ < 6) return memory;
    const auto count = read<uint32_t>(conductor + 0x58);
    MoverRequest request = movers.requests[movers.sent];
    movers.requests[movers.sent++] = {};
    if (movers.sent == movers.size) movers = {};
    addr_t args[4]{};
    for (unsigned i = 0; i < std::size(args); ++i)
        args[i] = threads->Run(modules->Symbol(handle, "il2cpp_gchandle_get_target"), {request.handles[i]});
    if (count && args[0] == conductor && args[1] && args[2] && args[3]) {
        // The original prologue adds this request back before invoking the factory.
        memory = __remill_write_memory_32(memory, conductor + 0x58, count - 1);
        threads->Run(GAME_PC(833cd744), {args[0], args[1], args[2], args[3]});
    }
    release(request);
    return memory;
}
