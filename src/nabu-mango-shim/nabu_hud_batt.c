#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * nabu-hud-batt — Ultra-fast (<0.3ms) battery temperature & wattage reporter
 * for MangoHud's exec= slot on Xiaomi Pad 5 (SM8150 / PM8150B).
 *
 * Output format (UTF-8, single short line):
 *   On battery:       "41.2°C  -9.4W"
 *   Charging on USB:  "43.5°C  +7.2W"  (live USB wall input wattage)
 *   Hardware Bypass:  "42.0°C  BYPASS" (or "42.0°C  BYPASS -1.1W" if weak USB)
 */

static int read_str(const char *path, char *buf, size_t cap) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, cap - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) {
        buf[--n] = '\0';
    }
    return 0;
}

static long long read_ll(const char *path, long long def) {
    char buf[64];
    if (read_str(path, buf, sizeof(buf)) != 0) return def;
    char *end = NULL;
    long long v = strtoll(buf, &end, 10);
    return (end && end != buf) ? v : def;
}

int main(int argc, char **argv) {
    int mode = 0; /* 0 = combined, 1 = --temp only, 2 = --pwr only */
    if (argc >= 2) {
        if (strcmp(argv[1], "--temp") == 0) mode = 1;
        else if (strcmp(argv[1], "--pwr") == 0) mode = 2;
    }

    long long temp_deci = read_ll("/sys/class/power_supply/qcom-battery/temp", 0);
    double temp_c = (double)temp_deci / 10.0;
    if (mode == 1) {
        printf("%.1f°C\n", temp_c);
        return 0;
    }

    long long bat_p_uw = read_ll("/sys/class/power_supply/qcom-battery/power_now", 0);
    long long bat_i_ua = read_ll("/sys/class/power_supply/qcom-battery/current_now", 0);
    long long bat_v_uv = read_ll("/sys/class/power_supply/qcom-battery/voltage_now", 0);
    long long cap = read_ll("/sys/class/power_supply/qcom-battery/capacity", 0);
    long long end_thr = read_ll("/sys/class/power_supply/qcom-battery/charge_control_end_threshold", 100);
    long long usb_on = read_ll("/sys/class/power_supply/qcom-usb/online", 0);
    long long usb_v_uv = read_ll("/sys/class/power_supply/qcom-usb/voltage_now", 0);
    long long usb_i_ua = read_ll("/sys/class/power_supply/qcom-usb/current_now", 0);

    char status[32] = {0};
    read_str("/sys/class/power_supply/qcom-battery/status", status, sizeof(status));

    /* Linux power_supply convention on qcom_bms: >0 charging into battery, <0 discharging */
    double bat_w = (bat_p_uw != 0)
        ? ((double)bat_p_uw / 1e6)
        : (((double)bat_v_uv * (double)bat_i_ua) / 1e12);
    double usb_w = (usb_v_uv > 0 && usb_i_ua > 0)
        ? (((double)usb_v_uv * (double)usb_i_ua) / 1e12)
        : 0.0;

    if (fabs(bat_w) < 0.05) bat_w = 0.0;

    int is_bypass = (usb_on == 1) && (
        strcmp(status, "Not charging") == 0 ||
        (end_thr < 100 && cap >= end_thr)
    );

    char pwr[24];
    if (usb_on == 1) {
        if (is_bypass) {
            if (bat_w < -0.35) snprintf(pwr, sizeof(pwr), "BYP-%.1fW", fabs(bat_w));
            else snprintf(pwr, sizeof(pwr), "BYPASS");
        } else if (usb_w > 0.1) {
            snprintf(pwr, sizeof(pwr), "+%.1fW", usb_w);
        } else if (bat_w > 0.09) {
            snprintf(pwr, sizeof(pwr), "+%.1fW", bat_w);
        } else if (bat_w < -0.09) {
            snprintf(pwr, sizeof(pwr), "-%.1fW", fabs(bat_w));
        } else {
            snprintf(pwr, sizeof(pwr), "USB");
        }
    } else {
        snprintf(pwr, sizeof(pwr), "%.1fW", fabs(bat_w));
    }

    if (mode == 2) {
        printf("%s\n", pwr);
    } else {
        printf("%.1f°C %s\n", temp_c, pwr);
    }

    return 0;
}
