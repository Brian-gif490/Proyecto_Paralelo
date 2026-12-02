#ifndef TSP_COMMON_H
#define TSP_COMMON_H

#include <math.h>

#define MAX_POINTS 4096
#define MAX_PASSES 10000
#define MAX_HISTORY (MAX_PASSES + 2)
#define EARTH_RADIUS_KM 6371.0088
#define PI 3.14159265358979323846
#define AVG_OPERATION_SPEED_KMH 25.0
#define SERVICE_MIN_PER_STOP 5.0
#define TRAFFIC_LIGHT_DENSITY_PER_KM 1.4
#define TRAFFIC_LIGHT_WAIT_SEC 45.0
#define TRAFFIC_LIGHT_STOP_PROB 0.8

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

    if (h < 0.0) {
        h = 0.0;
    }
    if (h > 1.0) {
        h = 1.0;
    }

    return 2.0 * EARTH_RADIUS_KM * asin(sqrt(h));
}

static int traffic_lights_on_leg(double distance_km)
{
    int lights;

    if (distance_km <= 0.05) {
        return 0;
    }

    lights = (int)floor(distance_km * TRAFFIC_LIGHT_DENSITY_PER_KM + 0.5);
    return lights < 1 ? 1 : lights;
}

static double leg_cost_minutes(double distance_km, int lights)
{
    double travel = distance_km / AVG_OPERATION_SPEED_KMH * 60.0;
    double wait = lights * TRAFFIC_LIGHT_WAIT_SEC * TRAFFIC_LIGHT_STOP_PROB / 60.0;
    return travel + wait;
}

static int valid_point(const Point *point)
{
    if (point == NULL) {
        return 0;
    }
    if (!isfinite(point->lat) || !isfinite(point->lon)) {
        return 0;
    }
    if (point->lat < -90.0 || point->lat > 90.0) {
        return 0;
    }
    if (point->lon < -180.0 || point->lon > 180.0) {
        return 0;
    }
    if (point->name[0] == '\0') {
        return 0;
    }
    return 1;
}

static int find_depot_index(const Point *points, int n)
{
    for (int i = 0; i < n; i++) {
        if (points[i].id == 0) {
            return i;
        }
    }
    return -1;
}

static unsigned long long tour_hash_ids(const Point *points, const int *tour, int n)
{
    unsigned long long hash = 1469598103934665603ULL;

    for (int i = 0; i < n; i++) {
        unsigned int id = (unsigned int)points[tour[i]].id;

        for (int byte_index = 0; byte_index < 4; byte_index++) {
            unsigned char byte = (unsigned char)((id >> (byte_index * 8)) & 0xFFU);
            hash ^= (unsigned long long)byte;
            hash *= 1099511628211ULL;
        }
    }

    return hash;
}

#endif
