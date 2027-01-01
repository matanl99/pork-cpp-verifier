#!/usr/bin/env python3
"""STN-269: summaries/intrinsics.txt lists value operations only.

Checks names that must stay off the list (loads and their aliases, gathers
and scatters through other macros, statement macros, processor state,
undefined lanes) and names that must stay on it, so that a regenerated list
(tools/intrinsics_list.py) is held to the same exclusions.
"""
import sys
from pathlib import Path

LIST = Path(__file__).resolve().parent.parent / "summaries" / "intrinsics.txt"

ABSENT = {
    # loads, stores, gathers and scatters, also as aliases of other macros
    "_mm_loadu_si128", "_mm_load1_pd", "_mm_load_pd1", "_mm_load_ps1", "_mm_loaddup_pd", "_mm_storeu_si128",
    "_mm_i32gather_epi32", "_mm512_i32logather_pd", "_mm512_i32logather_epi64", "_mm512_mask_i32logather_pd",
    "_mm512_i32loscatter_pd", "_mm512_mask_i32loscatter_epi64", "_mm_prefetch", "_mm_stream_si128",
    # statements, not values
    "_MM_TRANSPOSE4_PS", "_MM_EXTRACT_FLOAT",
    # processor state and intrinsics without a result
    "_mm_getcsr", "_mm_setcsr", "_mm_sfence", "_mm_pause", "__rdtsc", "_rdrand32_step", "_rdpmc", "__readeflags",
    "_mm256_zeroupper",
    # undefined or unspecified lanes
    "_mm_undefined_ps", "_mm256_undefined_si256", "_mm256_castsi128_si256", "_mm512_castps256_ps512",
    "_mm256_castbf16128_pbh256", "_mm512_castbf16128_pbh512", "_mm512_castbf16256_pbh512",
    # helpers of the headers
    "__trunc64", "__zeroupper64",
}

PRESENT = {
    "_mm_add_epi16", "_mm_add_epi32", "_mm_shuffle_epi32", "_mm_cmpeq_epi8", "_mm_movemask_epi8", "_mm_set1_epi8",
    "_mm_cvtsi128_si32", "_mm_adds_epu8", "_mm_blendv_epi8", "_mm256_add_ps", "_mm256_permute2f128_ps",
    "_mm256_extract_epi32", "_mm256_castsi256_si128", "_mm_setzero_si128",
}


def main():
    names = {l.strip() for l in LIST.read_text().splitlines() if l.strip() and not l.startswith("#")}
    bad = sorted(ABSENT & names)
    missing = sorted(PRESENT - names)
    for n in bad:
        print(f"{LIST.name}: '{n}' is not a value operation but is listed")
    for n in missing:
        print(f"{LIST.name}: '{n}' is a value operation but is not listed")
    if bad or missing:
        return 1
    print(f"{LIST.name}: {len(names)} names, {len(ABSENT)} exclusions and {len(PRESENT)} controls hold")
    return 0


if __name__ == "__main__":
    sys.exit(main())
