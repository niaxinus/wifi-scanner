# 🛜 WiFi Scanner

Super-érzékeny WiFi hálózat szkenner C-ben, Linux rendszerekre.  
Minden elérhető információt kinyom a közelben lévő hálózatokról — jelerősségtől kezdve a titkosítás részletein át a gyártó azonosításáig.

---

## 📋 Kimeneti információk

| Mező | Leírás |
|------|--------|
| **SSID** | Hálózat neve (rejtett SSID esetén jelzi) |
| **BSSID** | Az access point MAC-címe |
| **Gyártó** | OUI-alapú gyártóazonosítás (TP-Link, ASUS, Huawei…) |
| **Frekvencia / Csatorna** | MHz pontossággal + sávszélesség (2.4 / 5 GHz) |
| **Jelerősség** | dBm érték + vizuális erősség-bar (0–100%) |
| **Titkosítás** | WPA3 🔒 / WPA2 🔒 / WPA 🔑 / WEP ⚠️ / Nyílt 🔓 |
| **Auth suite** | PSK, SAE, 802.1X (Enterprise) stb. |
| **Pairwise cipher** | CCMP, TKIP, GCMP stb. |
| **WiFi generáció** | 802.11b/g/n (WiFi4) / ac (WiFi5) / ax (WiFi6) |
| **Max adatsebesség** | Mbps |
| **Country code** | Az AP által hirdetett ország |
| **Rejtett SSID** | Felismeri és jelzi |
| **Utolsó látva** | Időbélyeg |

A végén **összefoglaló** is megjelenik: hány WPA3/WPA2/WPA/WEP/nyílt hálózat van, és sávonkénti bontás.

---

## ⚙️ Fordítás

```bash
gcc -O2 -o wifi_scanner wifi_scanner.c
```

Nincs külső függőség — csak a standard C könyvtár és a `wireless-tools` csomag szükséges (`iwlist`).

### wireless-tools telepítése (ha hiányzik)

```bash
# Debian / Ubuntu
sudo apt install wireless-tools

# Fedora / RHEL
sudo dnf install wireless-tools

# Arch
sudo pacman -S wireless_tools
```

---

## 🚀 Használat

```bash
# Megadott interfészen
sudo ./wifi_scanner wlp3s0

# Automatikus interfész-detektálással
sudo ./wifi_scanner

# Folyamatos figyelés (5 másodpercenként frissül)
watch -n 5 'sudo ./wifi_scanner wlp3s0'
```

> **Root jogosultság szükséges** — az aktív WiFi-scan csak privilegizált folyamatból indítható.

### Az interfész nevének lekérdezése

```bash
ifconfig | grep -oE '^wl[^ :]+'
# vagy
ip link show | grep wl
```

---

## 📸 Példa kimenet

```
╔══════════════════════════════════════════════════════════════╗
║       🛜  SUPER-ÉRZÉKENY WiFi SZKENNER  (C / nl80211)        ║
╚══════════════════════════════════════════════════════════════╝

🔍 Szkennelés interfészen: wlp3s0
⏳ Kérjük, várjon (aktív scan folyamatban)...

─────────────────────────────────────────────────────────────────
[01] 📡 SSID: TP-Link_B32E
     BSSID:    30:DE:4B:12:B3:2E   Gyártó: TP-Link
     Frekvencia: 2437.0 MHz   Csatorna: 6   Sáv: 2.4 GHz
     Jelerősség: -38 dBm   [██████████] 100%
     Titkosítás: 🔒 WPA2
     Auth suite: PSK
     Pairwise:   CCMP
     Max sebesség: 54 Mbps
     Szabványok: 802.11b/g
     Képességek: Group:CCMP
     Utolsó látva: 14:35:21
─────────────────────────────────────────────────────────────────

📊 ÖSSZEFOGLALÓ (8 hálózat)
  🔒 WPA3:  0   🔒 WPA2:  7   🔑 WPA:  1   ⚠️  WEP:  0   🔓 Nyílt: 0
  📻 2.4 GHz: 5   📻 5 GHz: 3
```

---

## 🔧 Technikai részletek

- **Backend:** `iwlist <iface> scan` (wireless-tools / WEXT kernel interface)
- **Gyártóazonosítás:** OUI lookup táblával (top 20+ gyártó)
- **Country code:** IEEE 802.11d IE tag (#7) hex dekódolásával
- **Rendezés:** Jelerősség szerint csökkenő sorrendbe rendezi a találatokat
- **Rejtett SSID:** üres ESSID esetén `<rejtett SSID>` felirat jelenik meg

---

## 📦 Fájlok

```
wifi_scanner.c   — forráskód
wifi_scanner     — lefordított bináris (fordítás után)
README.md        — ez a fájl
```
