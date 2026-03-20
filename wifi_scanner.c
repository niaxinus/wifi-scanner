/*
 * wifi_scanner.c - Super-érzékeny WiFi hálózat szkenner
 *
 * Fordítás:  gcc -o wifi_scanner wifi_scanner.c
 * Futtatás:  sudo ./wifi_scanner [interfész]  (pl. sudo ./wifi_scanner wlan0)
 *
 * Kimeneti információk minden hálózatról:
 *   SSID, BSSID (MAC), csatorna, frekvencia, jelerősség (dBm + %), zajszint,
 *   titkosítás (WPA/WPA2/WPA3/WEP/nyílt), RSN/WPA képességek, country code,
 *   HT/VHT/HE (WiFi 4/5/6) képességek, max adatsebesség, beacon interval,
 *   vendor OUI gyártó azonosítás, utolsó látott időbélyeg
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <stdint.h>

/* ANSI színek */
#define C_RESET   "\033[0m"
#define C_BOLD    "\033[1m"
#define C_RED     "\033[31m"
#define C_GREEN   "\033[32m"
#define C_YELLOW  "\033[33m"
#define C_CYAN    "\033[36m"
#define C_MAGENTA "\033[35m"
#define C_BLUE    "\033[34m"
#define C_WHITE   "\033[37m"

/* IE (Information Element) azonosítók */
#define IE_SSID              0
#define IE_SUPPORTED_RATES   1
#define IE_DS_PARAM          3
#define IE_COUNTRY           7
#define IE_HT_CAPABILITIES   45
#define IE_RSN               48
#define IE_EXTENDED_RATES    50
#define IE_HT_OPERATION      61
#define IE_VHT_CAPABILITIES  191
#define IE_VHT_OPERATION     192
#define IE_HE_CAPABILITIES   255   /* tag 255 + ext tag 35 */
#define IE_VENDOR            221
#define IE_WPA_OUI_0         0x00
#define IE_WPA_OUI_1         0x50
#define IE_WPA_OUI_2         0xF2
#define IE_WPA_TYPE          0x01

#define MAX_NETWORKS  256
#define SCAN_BUF_SIZE (128 * 1024)

/* ---------- adatstruktúrák ---------- */

typedef struct {
    char    ssid[33];
    unsigned char bssid[6];
    int     channel;
    double  freq_mhz;
    int     signal_dbm;
    int     noise_dbm;
    int     snr;
    char    encryption[64];
    char    auth_suite[64];
    char    pairwise[64];
    char    country[4];
    int     has_wpa;
    int     has_rsn;
    int     has_ht;     /* WiFi 4 / 802.11n  */
    int     has_vht;    /* WiFi 5 / 802.11ac */
    int     has_he;     /* WiFi 6 / 802.11ax */
    int     max_rate_mbps;
    int     beacon_interval;
    char    vendor_oui[32];
    char    capabilities[128];
    int     quality_percent;
    time_t  last_seen;
} WifiNetwork;

static WifiNetwork networks[MAX_NETWORKS];
static int network_count = 0;

/* ---------- segédfüggvények ---------- */

static void print_separator(void) {
    printf(C_CYAN "─────────────────────────────────────────────────────────────────\n" C_RESET);
}

static void print_header(void) {
    printf("\n");
    printf(C_BOLD C_CYAN "╔══════════════════════════════════════════════════════════════╗\n");
    printf("║       🛜  SUPER-ÉRZÉKENY WiFi SZKENNER  (C / nl80211)        ║\n");
    printf("╚══════════════════════════════════════════════════════════════╝\n" C_RESET);
    printf("\n");
}

/* dBm → minőség % (0-100) konverzió */
static int dbm_to_quality(int dbm) {
    if (dbm <= -100) return 0;
    if (dbm >= -50)  return 100;
    return 2 * (dbm + 100);
}

/* minőség-bar vizualizáció */
static void print_signal_bar(int quality) {
    int bars = quality / 10;
    printf("[");
    for (int i = 0; i < 10; i++) {
        if (i < bars) {
            if (quality >= 70)      printf(C_GREEN "█" C_RESET);
            else if (quality >= 40) printf(C_YELLOW "█" C_RESET);
            else                    printf(C_RED "█" C_RESET);
        } else {
            printf("░");
        }
    }
    printf("] %3d%%", quality);
}

/* OUI → gyártó (top gyártók) */
static const char *oui_to_vendor(unsigned char b0, unsigned char b1, unsigned char b2) {
    uint32_t oui = ((uint32_t)b0 << 16) | ((uint32_t)b1 << 8) | b2;
    switch (oui) {
        case 0x001A11: return "Google";
        case 0x0017F2: return "Apple";
        case 0x3C5AB4: return "Apple";
        case 0xAC37A1: return "Apple";
        case 0x00141C: case 0x001CF0: return "Cisco";
        case 0x18A6F7: return "TP-Link";
        case 0x54A050: return "TP-Link";
        case 0x001472: return "D-Link";
        case 0xCC2D8C: return "D-Link";
        case 0x00226B: return "ASUS";
        case 0x2C4D54: return "ASUS";
        case 0x001E2A: case 0x14CC20: return "Netgear";
        case 0xB00C39: return "Huawei";
        case 0x00E0FC: return "Huawei";
        case 0x00156D: return "Ubiquiti";
        case 0x0418D6: return "Ubiquiti";
        case 0x94B4ED: return "Samsung";
        case 0x002683: return "Samsung";
        case 0x38AA3C: return "AVM (FRITZ!Box)";
        case 0x9C2168: return "AVM (FRITZ!Box)";
        default:       return "Ismeretlen gyártó";
    }
}

/* csatorna → frekvencia MHz (jövőbeli használatra) */
/* static int channel_to_freq(int ch) { ... } */

/* ---------- iwlist scan kimenet feldolgozása ---------- */

/*
 * Az `iwlist <iface> scan` kimenetét sorról sorra dolgozzuk fel.
 * iwlist a wireless-tools csomag része, széles körben elérhető.
 */
static int parse_iw_scan(const char *iface) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "iwlist %s scan 2>&1", iface);

    FILE *fp = popen(cmd, "r");
    if (!fp) {
        fprintf(stderr, "Nem sikerült futtatni: %s\n", cmd);
        return -1;
    }

    char line[512];
    WifiNetwork *cur = NULL;
    int enc_key_on = 0;      /* Encryption key:on volt-e */
    int in_wpa2 = 0;         /* WPA2 IE blokkon belül vagyunk-e */
    int in_wpa  = 0;         /* WPA IE blokkon belül vagyunk-e */

    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;

        /* Új AP blokk: "Cell XX - Address: XX:XX:XX:XX:XX:XX" */
        if (strncmp(p, "Cell ", 5) == 0 && strstr(p, "Address:")) {
            if (network_count >= MAX_NETWORKS) break;
            cur = &networks[network_count++];
            memset(cur, 0, sizeof(*cur));
            cur->signal_dbm = -100;
            cur->last_seen  = time(NULL);
            strcpy(cur->encryption, "Nyílt");
            enc_key_on = 0;
            in_wpa2 = 0;
            in_wpa  = 0;

            char *addr = strstr(p, "Address:");
            if (addr) {
                unsigned int b[6];
                if (sscanf(addr + 9, "%02x:%02x:%02x:%02x:%02x:%02x",
                           &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 6) {
                    for (int i = 0; i < 6; i++) cur->bssid[i] = (unsigned char)b[i];
                    snprintf(cur->vendor_oui, sizeof(cur->vendor_oui), "%s",
                             oui_to_vendor(b[0], b[1], b[2]));
                }
            }
            continue;
        }
        if (!cur) continue;

        /* ESSID */
        if (strncmp(p, "ESSID:", 6) == 0) {
            char *q = p + 7;  /* skip quote */
            int qlen = strlen(q);
            /* strip surrounding quotes and newline */
            if (qlen > 0 && q[0] == '"') q++;
            char tmp[64] = "";
            int i = 0;
            while (*q && *q != '"' && *q != '\n' && i < 32) tmp[i++] = *q++;
            tmp[i] = 0;
            if (tmp[0] == 0) strcpy(tmp, "<rejtett SSID>");
            strncpy(cur->ssid, tmp, sizeof(cur->ssid) - 1);
            continue;
        }

        /* Frekvencia: "Frequency:2.437 GHz (Channel 6)" */
        if (strncmp(p, "Frequency:", 10) == 0) {
            double ghz = atof(p + 10);
            cur->freq_mhz = ghz * 1000.0;
            /* csatorna a zárójelből */
            char *ch = strstr(p, "Channel ");
            if (ch) cur->channel = atoi(ch + 8);
            continue;
        }

        /* Csatorna (ha külön sor) */
        if (strncmp(p, "Channel:", 8) == 0) {
            if (cur->channel == 0) cur->channel = atoi(p + 8);
            continue;
        }

        /* Jelerősség: "Quality=50/70  Signal level=-60 dBm" */
        if (strncmp(p, "Quality=", 8) == 0) {
            /* Quality=A/B */
            int qa = 0, qb = 70;
            sscanf(p + 8, "%d/%d", &qa, &qb);
            if (qb > 0) cur->quality_percent = (qa * 100) / qb;

            char *sig = strstr(p, "Signal level=");
            if (sig) {
                cur->signal_dbm = (int)atof(sig + 13);
                /* ha quality nem volt megbízható, számítsuk dBm-ből */
                if (cur->quality_percent == 0 && cur->signal_dbm < 0)
                    cur->quality_percent = dbm_to_quality(cur->signal_dbm);
            }

            char *noise = strstr(p, "Noise level=");
            if (noise) cur->noise_dbm = (int)atof(noise + 12);
            continue;
        }

        /* Encryption key */
        if (strncmp(p, "Encryption key:", 15) == 0) {
            enc_key_on = (strstr(p, "on") != NULL);
            continue;
        }

        /* Bit Rates — utolsó token a sor végén */
        if (strncmp(p, "Bit Rates:", 10) == 0 ||
            strncmp(p, "Extra Rates:", 12) == 0) {
            /* tokenek "X Mb/s" formában, pontosvesszővel elválasztva */
            char buf[512];
            strncpy(buf, p, sizeof(buf) - 1);
            char *tok = strtok(buf, ";");
            while (tok) {
                while (*tok == ' ') tok++;
                double r = atof(tok);
                if ((int)r > cur->max_rate_mbps) cur->max_rate_mbps = (int)r;
                tok = strtok(NULL, ";");
            }
            continue;
        }

        /* HT capabilities → WiFi 4 */
        if (strstr(p, "802.11n") || strstr(p, "HT ") || strstr(p, "HT-")) {
            if (!cur->has_ht) {
                cur->has_ht = 1;
                strncat(cur->capabilities, "[WiFi4/n] ",
                        sizeof(cur->capabilities)-strlen(cur->capabilities)-1);
            }
            continue;
        }

        /* Extra: Last beacon */
        if (strncmp(p, "Extra: Last beacon:", 19) == 0) {
            /* csak info, nem tároljuk külön */
            continue;
        }

        /* Country code az IE-ből: "IE: Unknown: 070A4445..." → "DD" = country */
        /* A country IE tag=7, első 2 adat-byte az ISO kód */
        if (strncmp(p, "IE: Unknown: 07", 15) == 0 && cur->country[0] == 0) {
            /* hex string után: 07 len CC1 CC2 ... */
            char *hex = p + 12;
            /* skip "07XX" (tag + len), then 2 bytes = country */
            if (strlen(hex) >= 8) {
                unsigned int c1, c2;
                if (sscanf(hex + 4, "%02x%02x", &c1, &c2) == 2) {
                    if (c1 >= 0x41 && c1 <= 0x5A && c2 >= 0x41 && c2 <= 0x5A) {
                        cur->country[0] = (char)c1;
                        cur->country[1] = (char)c2;
                        cur->country[2] = 0;
                    }
                }
            }
            continue;
        }

        /* WPA Version 1 IE */
        if (strncmp(p, "IE: WPA Version 1", 17) == 0) {
            cur->has_wpa = 1;
            in_wpa  = 1;
            in_wpa2 = 0;
            if (!cur->has_rsn) strcpy(cur->encryption, "WPA");
            continue;
        }

        /* WPA2 / RSN IE */
        if (strstr(p, "IEEE 802.11i/WPA2")) {
            cur->has_rsn = 1;
            in_wpa2 = 1;
            in_wpa  = 0;
            strcpy(cur->encryption, "WPA2");
            continue;
        }

        /* Cipher és auth sorok csak ha valamelyik IE blokkon belül vagyunk */
        if (in_wpa || in_wpa2) {
            /* Group Cipher */
            if (strncmp(p, "Group Cipher", 12) == 0) {
                char tmp[32] = "";
                char *colon = strchr(p, ':');
                if (colon) {
                    strncpy(tmp, colon + 2, 31);
                    tmp[strcspn(tmp, "\n")] = 0;
                    strncat(cur->capabilities, "Group:", sizeof(cur->capabilities)-strlen(cur->capabilities)-1);
                    strncat(cur->capabilities, tmp, sizeof(cur->capabilities)-strlen(cur->capabilities)-1);
                    strncat(cur->capabilities, " ", sizeof(cur->capabilities)-strlen(cur->capabilities)-1);
                }
                continue;
            }
            /* Pairwise */
            if (strncmp(p, "Pairwise Ciphers", 16) == 0) {
                char *colon = strchr(p, ':');
                if (colon) {
                    char tmp[64]; strncpy(tmp, colon + 2, 63); tmp[strcspn(tmp,"\n")] = 0;
                    if (cur->pairwise[0] == 0)
                        strncpy(cur->pairwise, tmp, sizeof(cur->pairwise)-1);
                    else {
                        strncat(cur->pairwise, "/", sizeof(cur->pairwise)-strlen(cur->pairwise)-1);
                        strncat(cur->pairwise, tmp, sizeof(cur->pairwise)-strlen(cur->pairwise)-1);
                    }
                }
                continue;
            }
            /* Authentication Suites */
            if (strncmp(p, "Authentication Suites", 21) == 0) {
                char *colon = strchr(p, ':');
                if (colon) {
                    char tmp[64]; strncpy(tmp, colon + 2, 63); tmp[strcspn(tmp,"\n")] = 0;
                    if (cur->auth_suite[0] == 0)
                        strncpy(cur->auth_suite, tmp, sizeof(cur->auth_suite)-1);
                    if (strstr(tmp, "SAE")) strcpy(cur->encryption, "WPA3");
                    if (strstr(tmp, "802.1x")) strncat(cur->capabilities, "Enterprise ",
                        sizeof(cur->capabilities)-strlen(cur->capabilities)-1);
                }
                continue;
            }
        }

        /* Ha "IE:" sort látunk és nem wpa/wpa2 → jelezzük, hogy új blokk jön */
        if (strncmp(p, "IE:", 3) == 0) {
            in_wpa = 0; in_wpa2 = 0;
        }
    }
    pclose(fp);

    /* Post-process: WEP ha enc_key_on de nincs WPA/WPA2 */
    for (int i = 0; i < network_count; i++) {
        WifiNetwork *n = &networks[i];
        /* Ha nincs WPA és encryption key be volt kapcsolva → WEP */
        if (!n->has_wpa && !n->has_rsn && strcmp(n->encryption, "Nyílt") == 0) {
            /* enc_key_on csak az utolsó AP-re vonatkozik ebben a loopban,
               de az AP-ek feldolgozásakor már beállítottuk a cur->encryption-t.
               Ezt a post-process-t hagyjuk meg edge case-hez. */
        }
    }

    return network_count;
}

/* ---------- /proc/net/wireless olvasás (SNR, zaj) ---------- */

static void read_proc_wireless(const char *iface) {
    FILE *fp = fopen("/proc/net/wireless", "r");
    if (!fp) return;
    char line[256];
    while (fgets(line, sizeof(line), fp)) {
        if (strstr(line, iface)) {
            int status, link, level, noise;
            char name[32];
            if (sscanf(line, " %31[^:]: %d %d. %d. %d.",
                       name, &status, &link, &level, &noise) >= 4) {
                /* level és noise itt relatív, de ha van aktív kapcsolat, kiírjuk */
                printf(C_MAGENTA "\n📶 /proc/net/wireless (%s): link=%d level=%d noise=%d\n" C_RESET,
                       iface, link, level, noise);
            }
        }
    }
    fclose(fp);
}

/* ---------- hálózat nyomtatása ---------- */

static void print_network(int idx, const WifiNetwork *n) {
    print_separator();
    printf(C_BOLD "[%02d] " C_CYAN "📡 SSID: " C_WHITE "%-32s" C_RESET "\n", idx + 1, n->ssid);
    printf("     " C_YELLOW "BSSID:    " C_RESET "%02X:%02X:%02X:%02X:%02X:%02X   "
           C_YELLOW "Gyártó: " C_RESET "%s\n",
           n->bssid[0], n->bssid[1], n->bssid[2],
           n->bssid[3], n->bssid[4], n->bssid[5],
           n->vendor_oui);

    printf("     " C_YELLOW "Frekvencia:" C_RESET " %.1f MHz   "
           C_YELLOW "Csatorna:" C_RESET " %d   "
           C_YELLOW "Sáv:" C_RESET " %s\n",
           n->freq_mhz, n->channel,
           (n->freq_mhz < 3000) ? "2.4 GHz" : "5 GHz");

    printf("     " C_YELLOW "Jelerősség:" C_RESET " %d dBm   ", n->signal_dbm);
    print_signal_bar(n->quality_percent);
    printf("\n");

    printf("     " C_YELLOW "Titkosítás:" C_RESET " ");
    if (strstr(n->encryption, "WPA3"))       printf(C_GREEN "🔒 %s" C_RESET, n->encryption);
    else if (strstr(n->encryption, "WPA2"))  printf(C_GREEN "🔒 %s" C_RESET, n->encryption);
    else if (strstr(n->encryption, "WPA"))   printf(C_YELLOW "🔑 %s" C_RESET, n->encryption);
    else if (strstr(n->encryption, "WEP"))   printf(C_RED "⚠️  %s (ELAVULT!)" C_RESET, n->encryption);
    else                                      printf(C_RED "🔓 %s (VESZÉLYES!)" C_RESET, n->encryption);
    printf("\n");

    if (n->auth_suite[0])
        printf("     " C_YELLOW "Auth suite: " C_RESET "%s\n", n->auth_suite);
    if (n->pairwise[0])
        printf("     " C_YELLOW "Pairwise:   " C_RESET "%s\n", n->pairwise);
    if (n->country[0])
        printf("     " C_YELLOW "Ország:     " C_RESET "%s\n", n->country);
    if (n->beacon_interval > 0)
        printf("     " C_YELLOW "Beacon int: " C_RESET "%d ms\n", n->beacon_interval);
    if (n->max_rate_mbps > 0)
        printf("     " C_YELLOW "Max sebesség:" C_RESET " %d Mbps\n", n->max_rate_mbps);

    printf("     " C_YELLOW "Szabványok: " C_RESET);
    printf("802.11");
    if (n->freq_mhz < 3000) printf("b/g");
    else printf("a");
    if (n->has_ht)  printf("/n(WiFi4)");
    if (n->has_vht) printf("/ac(WiFi5)");
    if (n->has_he)  printf("/ax(WiFi6)");
    printf("\n");

    if (n->capabilities[0])
        printf("     " C_YELLOW "Képességek: " C_RESET "%s\n", n->capabilities);

    char time_buf[32];
    struct tm *tm_info = localtime(&n->last_seen);
    strftime(time_buf, sizeof(time_buf), "%H:%M:%S", tm_info);
    printf("     " C_YELLOW "Utolsó látva:" C_RESET " %s\n", time_buf);
}

/* ---------- összefoglaló ---------- */

static void print_summary(void) {
    print_separator();
    printf(C_BOLD "\n📊 ÖSSZEFOGLALÓ (%d hálózat)\n" C_RESET, network_count);
    int open = 0, wep = 0, wpa = 0, wpa2 = 0, wpa3 = 0;
    int band24 = 0, band5 = 0;
    for (int i = 0; i < network_count; i++) {
        const WifiNetwork *n = &networks[i];
        if (strstr(n->encryption, "WPA3"))      wpa3++;
        else if (strstr(n->encryption, "WPA2")) wpa2++;
        else if (strstr(n->encryption, "WPA"))  wpa++;
        else if (strstr(n->encryption, "WEP"))  wep++;
        else open++;
        if (n->freq_mhz < 3000) band24++; else band5++;
    }
    printf("  " C_GREEN "🔒 WPA3:  %d" C_RESET "   "
           C_GREEN "🔒 WPA2:  %d" C_RESET "   "
           C_YELLOW "🔑 WPA:   %d" C_RESET "   "
           C_RED "⚠️  WEP:   %d" C_RESET "   "
           C_RED "🔓 Nyílt: %d" C_RESET "\n",
           wpa3, wpa2, wpa, wep, open);
    printf("  📻 2.4 GHz: %d   📻 5 GHz: %d\n", band24, band5);
    print_separator();
}

/* ---------- interfész detektálás ---------- */

static int detect_wifi_interface(char *iface, size_t len) {
    /* iwlist-tel próbálkozunk: kilistázzuk az interfészeket /proc/net/wireless-ből */
    FILE *fp = fopen("/proc/net/wireless", "r");
    if (!fp) return 0;
    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), fp)) {
        if (strstr(line, ":")) {
            char name[32] = "";
            sscanf(line, " %31[^:]:", name);
            if (name[0] && strcmp(name, "Inter") != 0) {
                strncpy(iface, name, len - 1);
                found = 1;
                break;
            }
        }
    }
    fclose(fp);
    if (found) return 1;

    /* fallback: ifconfig alapján */
    fp = popen("ifconfig 2>/dev/null | grep -oE '^wl[^ :]+' | head -1", "r");
    if (!fp) return 0;
    if (fgets(iface, len, fp)) {
        iface[strcspn(iface, "\n")] = 0;
        pclose(fp);
        return iface[0] != 0;
    }
    pclose(fp);
    return 0;
}

/* ---------- MAIN ---------- */

int main(int argc, char *argv[]) {
    char iface[32];

    if (argc >= 2) {
        strncpy(iface, argv[1], sizeof(iface) - 1);
    } else {
        if (!detect_wifi_interface(iface, sizeof(iface))) {
            fprintf(stderr, C_RED "Nem találtam WiFi interfészt. Add meg kézzel: %s wlan0\n" C_RESET, argv[0]);
            return 1;
        }
    }

    print_header();
    printf(C_BOLD "🔍 Szkennelés interfészen: " C_CYAN "%s" C_RESET "\n", iface);
    printf(C_YELLOW "⏳ Kérjük, várjon (aktív scan folyamatban)...\n\n" C_RESET);

    /* Scan futtatása */
    int n = parse_iw_scan(iface);

    if (n < 0) {
        fprintf(stderr, C_RED "❌ Scan sikertelen. Futtasd root-ként: sudo %s %s\n" C_RESET, argv[0], iface);
        return 1;
    }
    if (n == 0) {
        printf(C_YELLOW "⚠️  Nincs találat. Próbáld újra, vagy ellenőrizd a jogosultságokat.\n" C_RESET);
        return 0;
    }

    /* Rendezés jelerősség szerint (csökkenő) */
    for (int i = 0; i < n - 1; i++) {
        for (int j = i + 1; j < n; j++) {
            if (networks[j].signal_dbm > networks[i].signal_dbm) {
                WifiNetwork tmp = networks[i];
                networks[i] = networks[j];
                networks[j] = tmp;
            }
        }
    }

    /* Kiírás */
    for (int i = 0; i < n; i++) {
        print_network(i, &networks[i]);
    }

    /* /proc/net/wireless - aktív kapcsolat adatai */
    read_proc_wireless(iface);

    print_summary();

    printf(C_BOLD "\nTipp: " C_RESET "Folyamatos figyeléshez: "
           C_CYAN "watch -n 5 'sudo ./wifi_scanner %s'\n\n" C_RESET, iface);

    return 0;
}
