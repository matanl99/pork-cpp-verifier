// Förslag till korpus (FORSLAG_K6_TRADAR.md, förslag 2). Samma kod som
// 341_stone_openmp.cpp, men utan -fopenmp: pragman ignoreras, koden är sekventiell och
// ska bli Stone. (Med flaggan underkänns den, se 341_stone_openmp.cpp.)

// rules: STN-13, STN-169
// expect: stone
int omp_sum(int k) {
    int sum = 0;
#pragma omp parallel for
    for (int i = 0; i < 100; ++i) sum += k;
    return sum;
}
