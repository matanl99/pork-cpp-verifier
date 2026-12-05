// pork-args: --extra-arg=-fopenmp
// Förslag till korpus (FORSLAG_K6_TRADAR.md, förslag 2). Med -fopenmp är
// direktivet ett eget uttryck och underkänns (STN-13), redan i dag.
// 342_stone_openmp_off.cpp är samma kod utan flaggan: pragman ignoreras, koden är
// sekventiell och ska bli Stone.

// rules: STN-13, STN-169
// expect: not-stone: unsupported statement: OMPParallelForDirective
int omp_sum(int k) {
    int sum = 0;
#pragma omp parallel for
    for (int i = 0; i < 100; ++i) sum += k;
    return sum;
}
