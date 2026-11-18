#define _POSIX_C_SOURCE 199309L

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <mpi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#define MAX_POINTS 4096
#define MAX_PASSES 10000
#define EARTH_RADIUS_KM 6371.0088
#define PI 3.14159265358979323846
#define KM_TOLERANCE 1e-6

typedef struct {
    int id;
    char name[128];
    double lat;
    double lon;
} Point;

static double deg2rad(double degrees)
{
    return degrees * PI / 180.0;
}

static double haversine_km(const Point *a, const Point *b)
{
    const double lat1 = deg2rad(a->lat);
    const double lat2 = deg2rad(b->lat);
    const double dlat = lat2 - lat1;
    const double dlon = deg2rad(b->lon - a->lon);
    const double sin_dlat = sin(dlat / 2.0);
    const double sin_dlon = sin(dlon / 2.0);
    double h = sin_dlat * sin_dlat +
               cos(lat1) * cos(lat2) * sin_dlon * sin_dlon;

    if (h > 1.0) {
        h = 1.0;
    }

    return 2.0 * EARTH_RADIUS_KM * asin(sqrt(h));
}

static void trim(char *s)
{
    size_t len = strlen(s);
    size_t start = 0;

    while (len > 0) {
        char c = s[len - 1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            break;
        }
        s[--len] = '\0';
    }

    while (s[start] == ' ' || s[start] == '\t') {
        start++;
    }

    if (start > 0) {
        memmove(s, s + start, strlen(s + start) + 1);
    }
}

static int load_csv(const char *path, Point *points, int max_points)
{
    FILE *fp = fopen(path, "r");
    char line[512];
    int count = 0;

    if (fp == NULL) {
        fprintf(stderr, "ERROR: no se pudo abrir '%s': %s\n",
                path, strerror(errno));
        return -1;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        int id;
        char name[128];
        double lat;
        double lon;

        line[strcspn(line, "\r\n")] = '\0';

        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }

        if (sscanf(line, "%d,%127[^,],%lf,%lf", &id, name, &lat, &lon) != 4) {
            continue;
        }

        if (count >= max_points) {
            fprintf(stderr, "ERROR: se excedio el maximo de %d puntos\n",
                    max_points);
            fclose(fp);
            return -1;
        }

        trim(name);
        points[count].id = id;
        snprintf(points[count].name, sizeof(points[count].name), "%s", name);
        points[count].lat = lat;
        points[count].lon = lon;
        count++;
    }

    fclose(fp);
    return count;
}

static double *build_distance_matrix(const Point *points, int n)
{
    double *dist = malloc((size_t)n * (size_t)n * sizeof(double));

    if (dist == NULL) {
        fprintf(stderr, "ERROR: memoria insuficiente para la matriz de distancias\n");
        return NULL;
    }

#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
    for (int i = 0; i < n; i++) {
        dist[(size_t)i * n + i] = 0.0;
        for (int j = i + 1; j < n; j++) {
            double d = haversine_km(&points[i], &points[j]);
            dist[(size_t)i * n + j] = d;
            dist[(size_t)j * n + i] = d;
        }
    }

    return dist;
}

static void nearest_neighbor(const double *dist, int n, int *tour)
{
    unsigned char *visited = calloc((size_t)n, sizeof(unsigned char));
    int current = 0;

    if (visited == NULL) {
        fprintf(stderr, "ERROR: memoria insuficiente para visited\n");
        return;
    }

    visited[0] = 1;
    tour[0] = 0;

    for (int step = 1; step < n; step++) {
        int best = -1;
        double best_dist = INFINITY;

        for (int j = 0; j < n; j++) {
            if (!visited[j]) {
                double d = dist[(size_t)current * n + j];
                if (d < best_dist) {
                    best_dist = d;
                    best = j;
                }
            }
        }

        visited[best] = 1;
        tour[step] = best;
        current = best;
    }

    free(visited);
}

static double tour_length(const double *dist, int n, const int *tour)
{
    double total = 0.0;

    for (int i = 0; i < n; i++) {
        int from = tour[i];
        int to = tour[(i + 1) % n];
        total += dist[(size_t)from * n + to];
    }

    return total;
}

static int ensure_parent_dir(const char *path)
{
    char buffer[512];
    char *slash;
    size_t len;

    len = strlen(path);
    if (len == 0 || len >= sizeof(buffer)) {
        return -1;
    }

    snprintf(buffer, sizeof(buffer), "%s", path);
    slash = strrchr(buffer, '/');
    if (slash == NULL) {
        return 0;
    }

    *slash = '\0';
    if (buffer[0] == '\0') {
        return 0;
    }

    for (char *p = buffer + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(buffer, 0777) != 0 && errno != EEXIST) {
                return -1;
            }
            *p = '/';
        }
    }

    if (mkdir(buffer, 0777) != 0 && errno != EEXIST) {
        return -1;
    }

    return 0;
}

static void print_json_string(FILE *fp, const char *value)
{
    fputc('"', fp);
    for (const unsigned char *p = (const unsigned char *)value; *p != '\0'; p++) {
        switch (*p) {
        case '"':
            fputs("\\\"", fp);
            break;
        case '\\':
            fputs("\\\\", fp);
            break;
        case '\b':
            fputs("\\b", fp);
            break;
        case '\f':
            fputs("\\f", fp);
            break;
        case '\n':
            fputs("\\n", fp);
            break;
        case '\r':
            fputs("\\r", fp);
            break;
        case '\t':
            fputs("\\t", fp);
            break;
        default:
            if (*p < 0x20) {
                fprintf(fp, "\\u%04x", *p);
            } else {
                fputc(*p, fp);
            }
            break;
        }
    }
    fputc('"', fp);
}

static int read_reference(const char *path, double *ref_km, double *ref_t1)
{
    FILE *fp = fopen(path, "r");
    char line[512];
    int found_km = 0;
    int found_t1 = 0;

    if (fp == NULL) {
        return -1;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        if (!found_km && strstr(line, "\"distancia_km\"") != NULL) {
            if (sscanf(line, "%*[^:]: %lf", ref_km) == 1) {
                found_km = 1;
            }
        }
        if (!found_t1 && strstr(line, "\"t1_segundos\"") != NULL) {
            if (sscanf(line, "%*[^:]: %lf", ref_t1) == 1) {
                found_t1 = 1;
            }
        }
    }

    fclose(fp);
    return (found_km && found_t1) ? 0 : -1;
}

static int write_metrics_json(const char *path, const char *csv_path, int n,
                              int processes, int nodes, double tp_seconds,
                              double t1_seconds, double best_km,
                              double ref_km, int verified,
                              double speedup, double efficiency)
{
    FILE *fp;

    if (ensure_parent_dir(path) != 0) {
        fprintf(stderr, "ERROR: no se pudo crear el directorio para '%s': %s\n",
                path, strerror(errno));
        return -1;
    }

    fp = fopen(path, "w");
    if (fp == NULL) {
        fprintf(stderr, "ERROR: no se pudo escribir '%s': %s\n",
                path, strerror(errno));
        return -1;
    }

    fprintf(fp, "{\n");
    fprintf(fp, "  \"generado_por\": \"tsp_mpi\",\n");
    fprintf(fp, "  \"archivo_datos\": ");
    print_json_string(fp, csv_path);
    fprintf(fp, ",\n");
    fprintf(fp, "  \"puntos\": %d,\n", n);
    fprintf(fp, "  \"procesos\": %d,\n", processes);
    fprintf(fp, "  \"nodos\": %d,\n", nodes);
    fprintf(fp, "  \"metodo\": \"mpi_openmp_2opt\",\n");
    fprintf(fp, "  \"distancia_km\": %.9f,\n", best_km);
    fprintf(fp, "  \"distancia_referencia_km\": %.9f,\n", ref_km);
    fprintf(fp, "  \"delta_km\": %.9f,\n", fabs(best_km - ref_km));
    fprintf(fp, "  \"t1_referencia_segundos\": %.9f,\n", t1_seconds);
    fprintf(fp, "  \"tp_segundos\": %.9f,\n", tp_seconds);
    fprintf(fp, "  \"speedup\": %.6f,\n", speedup);
    fprintf(fp, "  \"eficiencia\": %.6f,\n", efficiency);
    fprintf(fp, "  \"verificado\": %s\n", verified ? "true" : "false");
    fprintf(fp, "}\n");

    if (fclose(fp) != 0) {
        fprintf(stderr, "ERROR: no se pudo cerrar '%s': %s\n",
                path, strerror(errno));
        return -1;
    }

    return 0;
}

int main(int argc, char **argv)
{
    int rank = 0;
    int size = 1;
    int name_len = 0;
    char hostname[MPI_MAX_PROCESSOR_NAME];
    char *all_hosts = NULL;
    int unique_hosts = 0;
    const char *csv_path = (argc > 1) ? argv[1] : "data/puntos_yacuiba.csv";
    const char *metrics_path = (argc > 2) ? argv[2] : getenv("TSP_METRICS_JSON");
    const char *reference_path = (argc > 3) ? argv[3] : getenv("TSP_REFERENCE_JSON");
    Point *points = NULL;
    double *dist = NULL;
    int *tour = NULL;
    int *pair_i = NULL;
    int *pair_k = NULL;
    int n = 0;
    int total_pairs = 0;
    int passes = 0;
    double best_km = 0.0;
    double t_start = 0.0;
    double t_end = 0.0;
    double tp_local = 0.0;
    double tp_seconds = 0.0;
    double ref_km = 0.0;
    double ref_t1 = 0.0;
    int have_ref = 0;
    int verified = 0;
    double speedup = 0.0;
    double efficiency = 0.0;

    MPI_Init(&argc, &argv);
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    if (metrics_path == NULL || metrics_path[0] == '\0') {
        metrics_path = "web/data/metricas_cluster.json";
    }
    if (reference_path == NULL || reference_path[0] == '\0') {
        reference_path = "web/data/ruta_resultado.json";
    }

    memset(hostname, 0, sizeof(hostname));
    MPI_Get_processor_name(hostname, &name_len);
    hostname[MPI_MAX_PROCESSOR_NAME - 1] = '\0';

    printf("[MPI] rank %d/%d | host=%s\n", rank, size, hostname);
    fflush(stdout);

    points = calloc(MAX_POINTS, sizeof(Point));
    if (points == NULL) {
        fprintf(stderr, "ERROR: memoria insuficiente para los puntos\n");
        MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
    }

    n = load_csv(csv_path, points, MAX_POINTS);
    if (n < 2) {
        fprintf(stderr, "ERROR: se necesitan al menos 2 puntos\n");
        free(points);
        MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
    }

    if (rank == 0) {
        all_hosts = calloc((size_t)size, MPI_MAX_PROCESSOR_NAME);
        if (all_hosts == NULL) {
            fprintf(stderr, "ERROR: sin memoria para recolectar hostnames\n");
            MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
        }
    }

    MPI_Gather(hostname, MPI_MAX_PROCESSOR_NAME, MPI_CHAR,
               all_hosts, MPI_MAX_PROCESSOR_NAME, MPI_CHAR,
               0, MPI_COMM_WORLD);

    if (rank == 0) {
        for (int i = 0; i < size; i++) {
            const char *h = all_hosts + (size_t)i * MPI_MAX_PROCESSOR_NAME;
            int seen = 0;

            for (int j = 0; j < i; j++) {
                const char *prev = all_hosts + (size_t)j * MPI_MAX_PROCESSOR_NAME;
                if (strcmp(h, prev) == 0) {
                    seen = 1;
                    break;
                }
            }

            if (!seen) {
                unique_hosts++;
            }
        }
    }

    MPI_Bcast(&unique_hosts, 1, MPI_INT, 0, MPI_COMM_WORLD);

    MPI_Barrier(MPI_COMM_WORLD);
    t_start = MPI_Wtime();

    dist = build_distance_matrix(points, n);
    tour = malloc((size_t)n * sizeof(int));
    total_pairs = (n - 1) * n / 2;
    pair_i = malloc((size_t)total_pairs * sizeof(int));
    pair_k = malloc((size_t)total_pairs * sizeof(int));

    if (dist == NULL || tour == NULL || pair_i == NULL || pair_k == NULL) {
        fprintf(stderr, "ERROR: memoria insuficiente para la optimizacion\n");
        MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
    }

    int pair_index = 0;
    for (int i = 0; i < n - 1; i++) {
        for (int k = i + 1; k < n; k++) {
            pair_i[pair_index] = i;
            pair_k[pair_index] = k;
            pair_index++;
        }
    }

    nearest_neighbor(dist, n, tour);

    while (passes <= MAX_PASSES) {
        double local_gain = 0.0;
        int local_p = INT_MAX;

#ifdef _OPENMP
#pragma omp parallel for schedule(static) reduction(max:local_gain)
#endif
        for (int p = 0; p < total_pairs; p++) {
            if (p % size != rank) {
                continue;
            }

            int i = pair_i[p];
            int k = pair_k[p];
            int a = tour[i];
            int b = tour[(i + 1) % n];
            int c = tour[k];
            int d = tour[(k + 1) % n];
            double before = dist[(size_t)a * n + b] + dist[(size_t)c * n + d];
            double after = dist[(size_t)a * n + c] + dist[(size_t)b * n + d];
            double gain = before - after;

            if (gain > local_gain) {
                local_gain = gain;
            }
        }

        if (local_gain <= 1e-12) {
            local_p = INT_MAX;
        } else {
#ifdef _OPENMP
#pragma omp parallel for schedule(static) reduction(min:local_p)
#endif
            for (int p = 0; p < total_pairs; p++) {
                if (p % size != rank) {
                    continue;
                }

                int i = pair_i[p];
                int k = pair_k[p];
                int a = tour[i];
                int b = tour[(i + 1) % n];
                int c = tour[k];
                int d = tour[(k + 1) % n];
                double before = dist[(size_t)a * n + b] + dist[(size_t)c * n + d];
                double after = dist[(size_t)a * n + c] + dist[(size_t)b * n + d];
                double gain = before - after;

                if (gain > 1e-12 && fabs(gain - local_gain) <= 1e-12 && p < local_p) {
                    local_p = p;
                }
            }
        }

        double global_gain = 0.0;
        int winning_p = INT_MAX;
        MPI_Allreduce(&local_gain, &global_gain, 1, MPI_DOUBLE, MPI_MAX,
                      MPI_COMM_WORLD);

        if (global_gain > 1e-12) {
            int candidate = INT_MAX;
            if (fabs(local_gain - global_gain) <= 1e-12) {
                candidate = local_p;
            }
            MPI_Allreduce(&candidate, &winning_p, 1, MPI_INT, MPI_MIN,
                          MPI_COMM_WORLD);
        }

        if (global_gain <= 1e-12 || winning_p == INT_MAX) {
            break;
        }

        int i = pair_i[winning_p];
        int k = pair_k[winning_p];
        int left = i + 1;
        int right = k;

        while (left < right) {
            int tmp = tour[left];
            tour[left] = tour[right];
            tour[right] = tmp;
            left++;
            right--;
        }

        passes++;
    }

    best_km = tour_length(dist, n, tour);
    t_end = MPI_Wtime();
    tp_local = t_end - t_start;
    MPI_Allreduce(&tp_local, &tp_seconds, 1, MPI_DOUBLE, MPI_MAX,
                  MPI_COMM_WORLD);

    if (rank == 0) {
        if (read_reference(reference_path, &ref_km, &ref_t1) == 0) {
            have_ref = 1;
        }
    }

    MPI_Bcast(&have_ref, 1, MPI_INT, 0, MPI_COMM_WORLD);
    if (have_ref) {
        MPI_Bcast(&ref_km, 1, MPI_DOUBLE, 0, MPI_COMM_WORLD);
        MPI_Bcast(&ref_t1, 1, MPI_DOUBLE, 0, MPI_COMM_WORLD);
        verified = fabs(best_km - ref_km) <= KM_TOLERANCE;
        if (ref_t1 > 0.0 && tp_seconds > 0.0) {
            speedup = ref_t1 / tp_seconds;
            efficiency = speedup / (double)size * 100.0;
        }
    }

    if (rank == 0) {
        printf("\n============================================================\n");
        printf(" TSP paralelo MPI/OpenMP - Recoleccion de residuos solidos\n");
        printf("============================================================\n");
        printf(" Archivo de datos  : %s\n", csv_path);
        printf(" Puntos cargados   : %d\n", n);
        printf(" Procesos MPI      : %d\n", size);
        printf(" Nodos             : %d\n", unique_hosts);
        printf(" Metodo            : vecino mas cercano + 2-opt distribuido\n");
        printf("------------------------------------------------------------\n");
        printf(" Distancia total   : %.6f km\n", best_km);
        printf(" Pasadas 2-opt     : %d\n", passes);
        printf("============================================================\n");
        printf("=== TIEMPO DE EJECUCIÓN ===\n");
        printf("Tiempo Paralelo (Tp) con %d nodos: %.4f segundos\n",
               unique_hosts, tp_seconds);
        printf("Tiempo Paralelo (Tp) con %d procesos: %.4f segundos\n",
               size, tp_seconds);
        printf("Tiempo Secuencial (T1) de referencia: %.4f segundos\n", ref_t1);
        printf("Speedup (T1/Tp)    : %.4fx\n", speedup);
        printf("Eficiencia         : %.1f%%\n", efficiency);

        if (verified) {
            printf("[VERIFICACIÓN] ¡Éxito! La ruta paralela coincide exactamente con la solución óptima esperada, distancia mínima: %.6f km\n",
                   best_km);
        } else if (have_ref) {
            printf("[VERIFICACIÓN] ADVERTENCIA: distancia paralela %.6f km != referencia %.6f km\n",
                   best_km, ref_km);
        } else {
            printf("[VERIFICACIÓN] ADVERTENCIA: no se encontro la referencia secuencial en %s\n",
                   reference_path);
        }

        if (write_metrics_json(metrics_path, csv_path, n, size, unique_hosts,
                               tp_seconds, ref_t1, best_km, ref_km, verified,
                               speedup, efficiency) == 0) {
            printf(" JSON de métricas  : %s\n", metrics_path);
        }
        printf("============================================================\n");
        fflush(stdout);
    }

    free(all_hosts);
    free(pair_k);
    free(pair_i);
    free(tour);
    free(dist);
    free(points);

    MPI_Finalize();
    return EXIT_SUCCESS;
}
