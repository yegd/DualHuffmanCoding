/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_main.c
 * @brief 命令行参数与退出码。文件操作只依赖公共头 dhc.h。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include "dhc.h"
#include "dhc_bench.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(FILE *out)
{
    fprintf(out, "DHC v%s - lossless file compression (format v%d)\n"
          "Usage:\n"
          "  dhc compress <input> <output>\n"
          "  dhc decompress <input> <output>\n"
          "  dhc bench <file>\n"
          "  dhc selftest\n"
          "  dhc silesia [directory] [--allow-partial]\n"
          "  dhc prob80 [sizeMiB]\n"
          "  dhc prob <percent> [sizeMiB]\n"
          "  dhc --version\n"
          "  dhc --help | -h\n"
          "Use different input and output files. Success replaces the output.\n"
          "Exit codes: 0 success, 1 operation failed, 2 invalid arguments.\n",
          dhc_version_string(), DHC_FORMAT_VERSION);
}

static int run(int argc, char **argv)
{
    const char *cmd = argv[1];
    if (argc == 2 && !strcmp(cmd, "--version")) {
        printf("DHC %s (format v%d)\n", dhc_version_string(), DHC_FORMAT_VERSION);
        return 0;
    }
    if (argc == 2 && (!strcmp(cmd, "--help") || !strcmp(cmd, "-h"))) {
        usage(stdout);
        return 0;
    }
    if (argc == 4 && (!strcmp(cmd, "compress") || !strcmp(cmd, "decompress"))) {
        DhcStatus status = !strcmp(cmd, "compress")
            ? dhc_compress_file(argv[2], argv[3], NULL)
            : dhc_decompress_file(argv[2], argv[3], NULL);
        if (status == DHC_OK) return 0;
        fprintf(stderr, "dhc %s: %s (%s -> %s)\n", cmd, dhc_error_string(status),
                argv[2], argv[3]);
        return 1;
    }
    if (argc == 3 && !strcmp(cmd, "bench")) return dhc_bench_one(argv[2]);
    if (argc == 2 && !strcmp(cmd, "selftest")) return dhc_bench_selftest();
    if (!strcmp(cmd, "silesia")) {
        const char *dir = NULL;
        int partial = 0;
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--allow-partial") && !partial) partial = 1;
            else if (!dir && *argv[i] && argv[i][0] != '-') dir = argv[i];
            else return 2;
        }
        return dhc_bench_silesia(dir ? dir : "..", partial);
    }

    int custom = !strcmp(cmd, "prob");
    if (custom || !strcmp(cmd, "prob80")) {
        int next = custom ? 3 : 2;
        if (argc < next || argc > next + 1) return 2;
        char *end;
        double percent = 80.0;
        if (custom) {
            percent = strtod(argv[2], &end);
            if (*end || !(percent > 0.0 && percent <= 100.0)) return 2;
        }
        uint64_t bytes = 0;
        if (argc > next) {
            if (argv[next][0] < '0' || argv[next][0] > '9') return 2;
            errno = 0;
            unsigned long long mib = strtoull(argv[next], &end, 10);
            if (errno || *end || !mib || mib > DHC_PROB_LIMIT_MIB) return 2;
            bytes = (uint64_t)mib << 20;
        }
        return dhc_bench_prob(percent / 100.0, bytes);
    }
    return 2;
}

int main(int argc, char **argv)
{
    int result = argc > 1 ? run(argc, argv) : 2;
    if (result == 2) usage(stderr);
    return result == 0 ? 0 : (result == 2 ? 2 : 1);
}
