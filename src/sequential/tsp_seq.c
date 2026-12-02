#define _POSIX_C_SOURCE 199309L

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#include "../common/tsp_common.h"

static double now_seconds(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }

    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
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
    int line_number = 0;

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
        Point point;

        line_number++;
        line[strcspn(line, "\r\n")] = '\0';

        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        if (line_number == 1 && strncmp(line, "id,", 3) == 0) {
            continue;
        }

        if (sscanf(line, "%d,%127[^,],%lf,%lf", &id, name, &lat, &lon) != 4) {
            fprintf(stderr, "ERROR: linea %d mal formada en '%s'\n",
                    line_number, path);
            fclose(fp);
            return -1;
        }

        trim(name);
        point.id = id;
        snprintf(point.name, sizeof(point.name), "%s", name);
        point.lat = lat;
        point.lon = lon;

        if (!valid_point(&point)) {
            fprintf(stderr, "ERROR: coordenadas o nombre invalidos en la linea %d de '%s'\n",
                    line_number, path);
            fclose(fp);
            return -1;
        }

        for (int i = 0; i < count; i++) {
            if (points[i].id == id) {
                fprintf(stderr, "ERROR: id duplicado %d en la linea %d de '%s'\n",
                        id, line_number, path);
                fclose(fp);
                return -1;
            }
        }

        if (count >= max_points) {
            fprintf(stderr, "ERROR: se excedio el maximo de %d puntos\n",
                    max_points);
            fclose(fp);
            return -1;
        }

        points[count] = point;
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
        exit(EXIT_FAILURE);
    }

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

static int *build_light_matrix(const double *dist, int n)
{
    int *lights = malloc((size_t)n * (size_t)n * sizeof(int));

    if (lights == NULL) {
        fprintf(stderr, "ERROR: memoria insuficiente para la matriz de semaforos\n");
        exit(EXIT_FAILURE);
    }

    for (int i = 0; i < n; i++) {
        lights[(size_t)i * n + i] = 0;
        for (int j = i + 1; j < n; j++) {
            int count = traffic_lights_on_leg(dist[(size_t)i * n + j]);
            lights[(size_t)i * n + j] = count;
            lights[(size_t)j * n + i] = count;
        }
    }

    return lights;
}

static void nearest_neighbor(const double *dist, const int *lights, int n, int *tour)
{
    unsigned char *visited = calloc((size_t)n, sizeof(unsigned char));
    int current = 0;

    if (visited == NULL) {
        fprintf(stderr, "ERROR: memoria insuficiente para visited\n");
        exit(EXIT_FAILURE);
    }

    visited[0] = 1;
    tour[0] = 0;

    for (int step = 1; step < n; step++) {
        int best = -1;
        double best_cost = INFINITY;

        for (int j = 0; j < n; j++) {
            if (!visited[j]) {
                double cost = leg_cost_minutes(dist[(size_t)current * n + j],
                                               lights[(size_t)current * n + j]);
                if (cost < best_cost) {
                    best_cost = cost;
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

static double route_total_minutes(const double *dist, const int *lights, int n,
                                  const int *tour)
{
    double minutes = 0.0;

    for (int i = 0; i < n; i++) {
        int from = tour[i];
        int to = tour[(i + 1) % n];
        minutes += leg_cost_minutes(dist[(size_t)from * n + to],
                                    lights[(size_t)from * n + to]);
    }

    return minutes + (n - 1) * SERVICE_MIN_PER_STOP;
}

static int route_light_count(const int *lights, int n, const int *tour)
{
    int total = 0;

    for (int i = 0; i < n; i++) {
        total += lights[(size_t)tour[i] * n + tour[(i + 1) % n]];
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

static int write_result_json(const char *path, const char *csv_path,
                             const Point *points, const int *tour, int n,
                             int passes, double total_km, int light_count,
                              double total_minutes, int converged,
                              unsigned long long tour_hash,
                              const double *history, int history_count,
                              const double *history_time, int history_time_count,
                              double elapsed_seconds)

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
    fprintf(fp, "  \"generado_por\": \"tsp_seq\",\n");
    fprintf(fp, "  \"archivo_datos\": ");
    print_json_string(fp, csv_path);
    fprintf(fp, ",\n");
    fprintf(fp, "  \"puntos\": %d,\n", n);
    fprintf(fp, "  \"metodo\": \"vecino_mas_cercano_2opt_tiempo_semaforos\",\n");
    fprintf(fp, "  \"distancia_km\": %.9f,\n", total_km);
    fprintf(fp, "  \"semaforos_estimados\": %d,\n", light_count);
    fprintf(fp, "  \"espera_semaforos_segundos\": %.3f,\n",
            light_count * TRAFFIC_LIGHT_WAIT_SEC * TRAFFIC_LIGHT_STOP_PROB);
    fprintf(fp, "  \"tiempo_recorrido_minutos\": %.6f,\n",
            total_km / AVG_OPERATION_SPEED_KMH * 60.0);
    fprintf(fp, "  \"tiempo_recoleccion_minutos\": %.6f,\n",
            (n > 1 ? n - 1 : 0) * SERVICE_MIN_PER_STOP);
    fprintf(fp, "  \"tiempo_total_estimado_minutos\": %.6f,\n", total_minutes);
    fprintf(fp, "  \"pasadas_2opt\": %d,\n", passes);
    fprintf(fp, "  \"convergio\": %s,\n", converged ? "true" : "false");
    fprintf(fp, "  \"tour_hash\": %llu,\n", tour_hash);
    fprintf(fp, "  \"tour_ids\": [");

    for (int i = 0; i < n; i++) {
        fprintf(fp, "%s%d", i == 0 ? "" : ", ", points[tour[i]].id);
    }

    fprintf(fp, "],\n");
    fprintf(fp, "  \"t1_segundos\": %.9f,\n", elapsed_seconds);
    fprintf(fp, "  \"historial_distancias\": [");

    for (int i = 0; i < history_count; i++) {
        fprintf(fp, "%s%.9f", i == 0 ? "" : ", ", history[i]);
    }

    fprintf(fp, "],\n");
    fprintf(fp, "  \"historial_tiempo_total_minutos\": [");

    for (int i = 0; i < history_time_count; i++) {
        fprintf(fp, "%s%.6f", i == 0 ? "" : ", ", history_time[i]);
    }

    fprintf(fp, "],\n");
    fprintf(fp, "  \"ruta\": [\n");

    for (int i = 0; i < n; i++) {
        int idx = tour[i];

        fprintf(fp, "    {\"orden\": %d, \"id\": %d, \"nombre\": ",
                i, points[idx].id);
        print_json_string(fp, points[idx].name);
        fprintf(fp, ", \"lat\": %.9f, \"lon\": %.9f}%s\n",
                points[idx].lat, points[idx].lon, i == n - 1 ? "" : ",");
    }

    fprintf(fp, "  ]\n");
    fprintf(fp, "}\n");

    if (fclose(fp) != 0) {
        fprintf(stderr, "ERROR: no se pudo cerrar '%s': %s\n",
                path, strerror(errno));
        return -1;
    }

    return 0;
}

static int two_opt(const double *dist, const int *lights, int n, int *tour,
                   double *history, int max_history, int *history_count,
                   double *history_time, int max_history_time,
                   int *history_time_count)
{
    int improved = 1;
    int passes = 0;
    const int max_passes = MAX_PASSES;

    if (history != NULL && history_count != NULL) {
        *history_count = 0;
        if (max_history > 0) {
            history[0] = tour_length(dist, n, tour);
            *history_count = 1;
        }
    }
    if (history_time != NULL && history_time_count != NULL) {
        *history_time_count = 0;
        if (max_history_time > 0) {
            history_time[0] = route_total_minutes(dist, lights, n, tour);
            *history_time_count = 1;
        }
    }

    while (improved && passes < max_passes) {
        int best_i = -1;
        int best_k = -1;
        double best_gain = 0.0;

        improved = 0;

        for (int i = 0; i < n - 1; i++) {
            for (int k = i + 1; k < n; k++) {
                int a;
                int b;
                int c;
                int d;
                double before;
                double after;
                double gain;

                if (i == 0 && k == n - 1) {
                    continue;
                }

                a = tour[i];
                b = tour[(i + 1) % n];
                c = tour[k];
                d = tour[(k + 1) % n];

                before = leg_cost_minutes(dist[(size_t)a * n + b],
                                          lights[(size_t)a * n + b])
                    + leg_cost_minutes(dist[(size_t)c * n + d],
                                       lights[(size_t)c * n + d]);
                after = leg_cost_minutes(dist[(size_t)a * n + c],
                                         lights[(size_t)a * n + c])
                    + leg_cost_minutes(dist[(size_t)b * n + d],
                                       lights[(size_t)b * n + d]);
                gain = before - after;

                if (gain > best_gain + 1e-12) {
                    best_gain = gain;
                    best_i = i;
                    best_k = k;
                }
            }
        }

        if (best_i < 0 || best_k < 0) {
            break;
        }

        int left = best_i + 1;
        int right = best_k;
        while (left < right) {
            int tmp = tour[left];
            tour[left] = tour[right];
            tour[right] = tmp;
            left++;
            right--;
        }

        improved = 1;
        passes++;

        if (history != NULL && history_count != NULL && *history_count < max_history) {
            history[*history_count] = tour_length(dist, n, tour);
            (*history_count)++;
        }
        if (history_time != NULL && history_time_count != NULL
            && *history_time_count < max_history_time) {
            history_time[*history_time_count] = route_total_minutes(dist, lights, n, tour);
            (*history_time_count)++;
        }
    }

    return passes;
}

int main(int argc, char **argv)
{
    const char *csv_path = (argc > 1) ? argv[1] : "data/puntos_yacuiba.csv";
    const char *json_path = (argc > 2) ? argv[2] : getenv("TSP_RESULT_JSON");
    Point *points;
    double *dist;
    int *lights;
    double *history;
    double *history_time;
    int *tour;
    int n;
    int passes;
    int history_count = 0;
    int history_time_count = 0;
    double total_km;
    double total_minutes;
    int light_count;
    int converged;
    unsigned long long tour_hash;
    double t_start;
    double t_end;
    double t1;

    if (json_path == NULL || json_path[0] == '\0') {
        json_path = "web/data/ruta_resultado.json";
    }

    points = calloc(MAX_POINTS, sizeof(Point));
    if (points == NULL) {
        fprintf(stderr, "ERROR: memoria insuficiente para los puntos\n");
        return EXIT_FAILURE;
    }

    n = load_csv(csv_path, points, MAX_POINTS);
    if (n < 0) {
        free(points);
        return EXIT_FAILURE;
    }

    if (n < 2) {
        fprintf(stderr, "ERROR: se necesitan al menos 2 puntos\n");
        free(points);
        return EXIT_FAILURE;
    }

    int depot_index = find_depot_index(points, n);
    if (depot_index < 0) {
        fprintf(stderr, "ERROR: no se encontro el punto con id=0\n");
        free(points);
        return EXIT_FAILURE;
    }
    if (depot_index > 0) {
        Point depot = points[0];
        points[0] = points[depot_index];
        points[depot_index] = depot;
    }

    t_start = now_seconds();

    dist = build_distance_matrix(points, n);
    lights = build_light_matrix(dist, n);

    tour = malloc((size_t)n * sizeof(int));
    if (tour == NULL) {
        fprintf(stderr, "ERROR: memoria insuficiente para la ruta\n");
        free(lights);
        free(dist);
        free(points);
        return EXIT_FAILURE;
    }

    history = malloc((size_t)MAX_HISTORY * sizeof(double));
    history_time = malloc((size_t)MAX_HISTORY * sizeof(double));
    if (history == NULL || history_time == NULL) {
        fprintf(stderr, "ERROR: memoria insuficiente para el historial\n");
        free(history_time);
        free(history);
        free(tour);
        free(lights);
        free(dist);
        free(points);
        return EXIT_FAILURE;
    }

    nearest_neighbor(dist, lights, n, tour);
    passes = two_opt(dist, lights, n, tour, history, MAX_HISTORY, &history_count,
                     history_time, MAX_HISTORY, &history_time_count);
    total_km = tour_length(dist, n, tour);
    total_minutes = route_total_minutes(dist, lights, n, tour);
    light_count = route_light_count(lights, n, tour);
    converged = passes < MAX_PASSES;
    tour_hash = tour_hash_ids(points, tour, n);
    t_end = now_seconds();
    t1 = t_end - t_start;

    printf("============================================================\n");
    printf(" TSP secuencial - Recoleccion de residuos solidos (Yacuiba)\n");
    printf("============================================================\n");
    printf(" Archivo de datos  : %s\n", csv_path);
    printf(" Puntos cargados   : %d\n", n);
    printf(" Metodo            : vecino mas cercano + 2-opt por tiempo con semaforos\n");
    printf("------------------------------------------------------------\n");
    printf(" Ruta encontrada (deposito -> ... -> deposito):\n");

    for (int i = 0; i < n; i++) {
        int idx = tour[i];
        printf("   [%2d] id=%-3d %-32s (%.6f, %.6f)\n",
               i, points[idx].id, points[idx].name,
               points[idx].lat, points[idx].lon);
    }

    printf("   [%2d] regreso al deposito (id=%d)\n", n, points[tour[0]].id);
    printf("------------------------------------------------------------\n");
    printf(" Distancia total   : %.6f km\n", total_km);
    printf(" Semaforos         : %d (%.0f s espera efectiva)\n",
           light_count, light_count * TRAFFIC_LIGHT_WAIT_SEC * TRAFFIC_LIGHT_STOP_PROB);
    printf(" Tiempo total est. : %.2f min\n", total_minutes);
    printf(" Pasadas 2-opt     : %d\n", passes);
    printf("============================================================\n");
    printf("=== TIEMPO DE EJECUCIÓN ===\n");
    printf("Tiempo Secuencial (T1): %.4f segundos\n", t1);
    printf("Tiempo Secuencial (T1): %.6f milisegundos\n", t1 * 1e3);

    if (write_result_json(json_path, csv_path, points, tour, n,
                          passes, total_km, light_count, total_minutes,
                          converged, tour_hash,
                          history, history_count,
                          history_time, history_time_count, t1) == 0) {
        printf(" JSON exportado    : %s\n", json_path);
    }

    printf("============================================================\n");

    free(history_time);
    free(history);
    free(tour);
    free(lights);
    free(dist);
    free(points);

    return EXIT_SUCCESS;
}
