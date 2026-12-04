#include "TimeZone_md.c"
int main(void) {
    char tmp[PATH_MAX];
    char zoneinfo[PATH_MAX], area[PATH_MAX], zone[PATH_MAX], other[PATH_MAX];
    char data[] = { 'T', 'Z', '\0', 42 };
    const char *parent = getenv("TMPDIR");
    if (parent == NULL) parent = "/tmp";
    if (snprintf(tmp, sizeof(tmp), "%s/bamboo-timezone-XXXXXX", parent) >= (int)sizeof(tmp)) return 1;
    if (mkdtemp(tmp) == NULL) return 1;
    snprintf(zoneinfo, sizeof(zoneinfo), "%s/zoneinfo", tmp);
    snprintf(area, sizeof(area), "%s/Area", zoneinfo);
    snprintf(zone, sizeof(zone), "%s/City", area);
    snprintf(other, sizeof(other), "%s/Other", zoneinfo);
    if (mkdir(zoneinfo, 0700) || mkdir(area, 0700)) return 1;
    FILE *f = fopen(zone, "wb");
    if (f == NULL || fwrite(data, 1, sizeof(data), f) != sizeof(data) || fclose(f)) return 1;
    f = fopen(other, "wb");
    if (f == NULL || fwrite("not-a-zone", 1, 10, f) != 10 || fclose(f)) return 1;
    ZONEINFO_DIR = zoneinfo;
    char *match = findZoneinfoFile(data, sizeof(data), zoneinfo);
    if (match == NULL || strcmp(match, "Area/City") != 0) {
        fprintf(stderr, "incorrect time-zone match: %s\n", match ? match : "(null)");
        return 1;
    }
    free(match);
    if (findZoneinfoFile("absent", 6, zoneinfo) != NULL) return 1;
    if (unlink(zone) || unlink(other) || rmdir(area) || rmdir(zoneinfo) || rmdir(tmp)) return 1;
    puts("PASS Android time-zone directory scan");
    return 0;
}
