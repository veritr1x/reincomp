#include "../library-stories.h"
#include "../library-stories-arm.h"
#include <cassert>
#include <iterator>

// Exercise both implementations without a game or a save. The ARM image
// contains just the expected calls, all other instructions start at zero.
static std::map<addr_t, std::function<bool(State &)>> hooks;
bool recomp::TryGuestInterceptor(addr_t pc, std::function<bool(State &)> callback) {
    return hooks.emplace(pc, callback).second;
}

static unsigned fail_at;
static int write_word(uint32_t *address, uint32_t word) {
    if (fail_at && !--fail_at) return -1;
    *address = word;
    return 0;
}

int main() {
#ifdef _WIN32
    const char *file = "server/skip_startup.conf";
#else
    const char *file = "save/skip_startup.conf";
#endif
#ifdef REINCOMP_JP
    constexpr int jp = 1;
#else
    constexpr int jp = 0;
#endif
    std::filesystem::create_directory(std::filesystem::path(file).parent_path());
    for (auto value : {"enabled=on\n", "unlock_all_stories=off\n", "other_unlock_all_stories=on\n"}) {
        std::ofstream(file, std::ios::binary) << value;
        library_stories::install();
        assert(hooks.empty() && !library_stories_enabled(file));
    }
    std::ofstream(file, std::ios::binary) << "skip_news=on\r\nunlock_all_stories=on\r\n";
    assert(library_stories_enabled(file));
    library_stories::install();
    assert(hooks.size() == std::size(library_stories::checks));
    std::vector<uint32_t> image(0x3100000 / 4);
    auto base = reinterpret_cast<uint8_t *>(image.data());
    State state{};
    for (auto &pair : library_calls) {
        auto call = pair[jp];
        image.at(call.at / 4) = library_branch(call);
        auto &hook = hooks.at(0x80000000u + call.target);
        state.gpr.x0.qword = 77;
        state.gpr.x30.qword = 0x80000000u + call.at;
        assert(!hook(state) && state.gpr.x0.qword == 77);
        state.gpr.x30.qword += 4;
        assert(hook(state) && state.gpr.x0.qword == 1);
    }
    auto &last = image.at(std::end(library_calls)[-1][jp].at / 4);
    last ^= 1;
    assert(library_stories_apply(base, jp, write_word) == -1);
    last ^= 1;
    fail_at = 9;
    assert(library_stories_apply(base, jp, write_word) == -1);
    assert(!fail_at);
    for (auto &pair : library_calls) assert(image.at(pair[jp].at / 4) == library_branch(pair[jp]));
    assert(library_stories_apply(base, jp, write_word) == 0);
    for (auto &pair : library_calls) assert(image.at(pair[jp].at / 4) == 0x52800020);
}
