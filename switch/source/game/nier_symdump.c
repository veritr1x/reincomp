/* nier_symdump.c -- bring-up aid (emulator builds): writes every C# method of the running game
 * with its address in libil2cpp to symbols.txt in the game folder, from the il2cpp runtime's
 * own reflection API. Runs once, on the main thread, when the file "dumpsyms" is in the game
 * folder. Lines: "<rva hex> <image> <Namespace.Class>$$<Method>". */
#ifdef NIER_EMU
#include <stdint.h>
#include <stdio.h>

#include "nier_symdump.h"
#include "util.h"

typedef void *(*sym_fn)(void *ctx, const char *name);

void nier_symdump(uintptr_t il2cpp_base, size_t il2cpp_size, sym_fn sym, void *ctx) {
  FILE *want = fopen("sdmc:/switch/nier_nx/dumpsyms", "rb");
  if (!want) return;
  fclose(want);
  void *(*domain_get)(void) = sym(ctx, "il2cpp_domain_get");
  void **(*get_assemblies)(void *, size_t *) = sym(ctx, "il2cpp_domain_get_assemblies");
  void *(*assembly_image)(void *) = sym(ctx, "il2cpp_assembly_get_image");
  const char *(*image_name)(void *) = sym(ctx, "il2cpp_image_get_name");
  size_t (*class_count)(void *) = sym(ctx, "il2cpp_image_get_class_count");
  void *(*image_class)(void *, size_t) = sym(ctx, "il2cpp_image_get_class");
  void **(*class_methods)(void *, void **) = sym(ctx, "il2cpp_class_get_methods");
  const char *(*method_name)(void *) = sym(ctx, "il2cpp_method_get_name");
  const char *(*class_name)(void *) = sym(ctx, "il2cpp_class_get_name");
  const char *(*class_ns)(void *) = sym(ctx, "il2cpp_class_get_namespace");
  void *(*declaring)(void *) = sym(ctx, "il2cpp_class_get_declaring_type");
  if (!domain_get || !get_assemblies || !assembly_image || !image_name || !class_count || !image_class ||
      !class_methods || !method_name || !class_name || !class_ns || !declaring) {
    debugPrintf("[syms] the il2cpp reflection API is incomplete: no dump\n");
    return;
  }
  FILE *out = fopen("sdmc:/switch/nier_nx/symbols.txt", "wb");
  if (!out) return;
  size_t nasm = 0, nmeth = 0, nclass = 0;
  void **asms = get_assemblies(domain_get(), &nasm);
  for (size_t a = 0; a < nasm; a++) {
    void *img = assembly_image(asms[a]);
    const char *iname = image_name(img);
    const size_t n = class_count(img);
    for (size_t c = 0; c < n; c++) {
      void *k = image_class(img, c);
      if (!k) continue;
      nclass++;
      char cls[384];
      void *outer = declaring(k);
      if (outer) snprintf(cls, sizeof cls, "%s.%s.%s", class_ns(outer), class_name(outer), class_name(k));
      else       snprintf(cls, sizeof cls, "%s.%s", class_ns(k), class_name(k));
      void *iter = NULL;
      for (void **m; (m = class_methods(k, &iter)) != NULL;) {
        const uintptr_t p = (uintptr_t)m[0];      /* MethodInfo.methodPointer */
        if (p < il2cpp_base || p >= il2cpp_base + il2cpp_size) continue;
        fprintf(out, "%07lx %s %s$$%s\n", (unsigned long)(p - il2cpp_base), iname, cls, method_name(m));
        nmeth++;
      }
    }
  }
  fclose(out);
  remove("sdmc:/switch/nier_nx/dumpsyms");
  debugPrintf("[syms] %zu methods of %zu classes in %zu assemblies -> symbols.txt\n", nmeth, nclass, nasm);
}
#else
typedef int nier_symdump_unused;
#endif
