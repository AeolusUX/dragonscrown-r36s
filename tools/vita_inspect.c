/* SPDX-License-Identifier: GPL-3.0-or-later
 * vita-inspect: list a Vita executable's segments and imports by name.
 * Runs on any host. Prints names only; never writes game code anywhere.
 */
#include <stdio.h>
#include <string.h>

#include "../src/nid_db.h"
#include "../src/vita_elf.h"

int main(int argc, char **argv)
{
    int summary = 0;
    int first = 1;
    if (argc > 1 && strcmp(argv[1], "--summary") == 0) {
        summary = 1;
        first = 2;
    }
    if (argc <= first) {
        fprintf(stderr, "usage: %s [--summary] <eboot.bin|module.suprx>...\n",
                argv[0]);
        return 2;
    }
    int status = 0;
    for (int a = first; a < argc; a++) {
        VitaModule m;
        char err[256];
        if (vita_module_load_file(argv[a], &m, err, sizeof(err))) {
            fprintf(stderr, "%s: %s\n", argv[a], err);
            status = 1;
            continue;
        }
        unsigned total = 0, unnamed = 0;
        printf("# %s module=%s type=%#x start=%#x\n", argv[a], m.module_name,
               m.e_type, m.module_start);
        if (m.num_relocations)
            printf("applied relocations=%u\n", m.num_relocations);
        for (uint32_t i = 0; i < m.num_segments; i++)
            if (m.segments[i].data)
                printf("segment %u vaddr=%#010x memsz=%#x flags=%#x\n", i,
                       m.segments[i].vaddr, m.segments[i].memsz,
                       m.segments[i].flags);
        for (uint32_t i = 0; i < m.num_imports; i++) {
            const VitaImportLib *l = &m.imports[i];
            printf("library %s nid=%08X functions=%u variables=%u\n",
                   l->library, l->library_nid, l->num_functions, l->num_vars);
            for (uint32_t f = 0; f < l->num_functions; f++) {
                const char *n = nid_lookup(l->library, l->func_nids[f]);
                total++;
                unnamed += n == NULL;
                if (!summary)
                    printf("  %08X %s\n", l->func_nids[f], n ? n : "?");
            }
            for (uint32_t v = 0; v < l->num_vars; v++) {
                const char *n = nid_lookup(l->library, l->var_nids[v]);
                total++;
                unnamed += n == NULL;
                if (!summary)
                    printf("  %08X %s (variable)\n", l->var_nids[v], n ? n : "?");
            }
        }
        printf("total imports=%u libraries=%u unnamed=%u\n", total,
               m.num_imports, unnamed);
        vita_module_free(&m);
    }
    return status;
}
