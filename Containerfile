ARG BASE_IMAGE=ghcr.io/armada-os/armada:testing
FROM ${BASE_IMAGE}

LABEL org.opencontainers.image.title="Armada OS for Xiaomi Pad 5 (nabu)"
LABEL org.opencontainers.image.description="SteamOS-like ARM64 Linux (Gamescope, Steam, FEX, Proton, KDE Plasma) ported to Xiaomi Pad 5 with improved Linux 7.4 kernel and 33W USB-PD PPS fast charging"

# 1. Replace generic handheld kernel with our improved Xiaomi Pad 5 Linux 7.4 kernel
COPY build/kernel/nabu-kernel-payload.tar.gz /tmp/nabu-kernel-payload.tar.gz
COPY build/kernel/kernel-release.txt /tmp/kernel-release.txt
COPY build/nabu-rpm-repo/ /tmp/nabu-rpm-repo/

RUN set -eux; \
    KVER="$(tr -d '\r\n' < /tmp/kernel-release.txt)"; \
    rm -rf /usr/lib/modules/* /boot/vmlinuz-* /boot/initramfs-* /boot/dtb* 2>/dev/null || true; \
    tar -C / -xzf /tmp/nabu-kernel-payload.tar.gz; \
    rm -f /tmp/nabu-kernel-payload.tar.gz; \
    test -f "/usr/lib/modules/${KVER}/vmlinuz"; \
    test -f "/usr/lib/modules/${KVER}/dtb/qcom/sm8150-xiaomi-nabu.dtb"; \
    depmod -a "${KVER}"

# 2. Install Xiaomi Pad 5 hardware firmware, ALSA UCM2, sensor/DSP daemons, VA-API, UKI tools, SSH
RUN set -eux; \
    dnf install -y \
        --disablerepo="terra*" \
        --repofrompath="nabu,file:///tmp/nabu-rpm-repo" \
        --nogpgcheck \
        --setopt=install_weak_deps=False \
        --allowerasing \
        xiaomi-nabu-firmware \
        xiaomi-nabu-alsa \
        nabu-autobrightness \
        nabu-pmac \
        nabu-torch \
        psmisc \
        qrtr \
        rmtfs \
        tqftpserv \
        systemd-ukify \
        systemd-boot-unsigned \
        dracut \
        openssh-server \
        e2fsprogs \
        dosfstools; \
    rpm -Uvh --nodeps --nosignature \
        /tmp/nabu-rpm-repo/nabu-tablet-mode-*.rpm \
        /tmp/nabu-rpm-repo/libssc-*.rpm \
        /tmp/nabu-rpm-repo/iio-sensor-proxy-*.rpm; \
    # Remove stale uncompressed Adreno 640 SQE (0x016ee190) / GMU from xiaomi-nabu-firmware
    # so the kernel loads qcom-firmware's newer a630_sqe.fw.xz (0x016ee207) & a640_gmu.bin.xz.
    if test -f /usr/lib/firmware/qcom/a630_sqe.fw.xz; then rm -f /usr/lib/firmware/qcom/a630_sqe.fw; fi; \
    if test -f /usr/lib/firmware/qcom/a640_gmu.bin.xz; then rm -f /usr/lib/firmware/qcom/a640_gmu.bin; fi; \
    # Enable FEX-Emu Multiblock JIT (+47% x86/x64 CPU speed on Snapdragon 860; per-app AppConfig still overrides)
    python3 -c 'import json, pathlib; p=pathlib.Path("/usr/share/fex-emu/Config.json"); d=json.loads(p.read_text()); d.setdefault("Config",{})["Multiblock"]="1"; p.write_text(json.dumps(d,indent=2)+"\n")' 2>/dev/null || true; \
    rm -rf /tmp/nabu-rpm-repo; \
    dnf clean all || true

# 3. Copy Xiaomi Pad 5 Armada device profile, fast-charge PPS daemon, udev/dracut/systemd files
COPY system_files/ /

RUN set -eux; \
    chmod 0755 \
        /usr/libexec/armada/armada-game-opt \
        /usr/libexec/armada/armada-nabu-ppsd \
        /usr/libexec/armada/armada-nabu-isolator \
        /usr/libexec/armada/armada-nabu-wifi-bdf \
        /usr/libexec/armada/armada-usbgadget \
        /usr/libexec/armada/gamescope-nabu \
        /usr/libexec/armada/nabu-als-bridge \
        /usr/libexec/armada/nabu-hud-batt \
        /usr/libexec/armada/nabu-touch-matrix \
        /usr/share/decky-plugins/armada-touch-controls/bin/armada-touch-overlay \
        /usr/share/decky-plugins/armada-auto-opt/launch.sh \
        /usr/lib64/libVkLayer_armada_nabu_gs_opt.so \
        /usr/lib64/libnabu-mango-shim.so \
        /usr/libexec/nabu/nabu-uki-regenerate \
        /usr/local/bin/mangoapp \
        /usr/bin/armada-game-opt \
        /usr/bin/armada-nabu-charge-status \
        /usr/bin/armada-nabu-perf-status \
        /usr/bin/armada-nabu-update \
        /usr/bin/nabu-bypass \
        /usr/bin/steam-now; \
    chown -R root:root \
        /usr/share/decky-plugins/armada-touch-controls \
        /usr/share/decky-plugins/armada-nabu-power \
        /usr/share/decky-plugins/armada-auto-opt \
        /usr/libexec/armada/armada-game-opt \
        /usr/libexec/armada/nabu-als-bridge \
        /usr/libexec/armada/nabu-hud-batt \
        /usr/libexec/armada/armada-nabu-ppsd \
        /usr/lib64/libnabu-mango-shim.so \
        /usr/local/bin/mangoapp \
        /etc/MangoHud \
        /etc/systemd/system/hexagonrpcd-sdsp.service.d \
        /etc/inputplumber/devices/05-armada-touch-ignore.yaml; \
    chmod 0440 /etc/sudoers.d/99-armada-nabu-touch; \
    setcap cap_sys_nice=eip /usr/bin/gamescope 2>/dev/null || true

# 4. Integrate Xiaomi Pad 5 (SM8150-AC) into Armada's device-env and power-profiles.conf
RUN python3 - <<'PY'
from pathlib import Path

# Patch /usr/libexec/armada/device-env
de = Path("/usr/libexec/armada/device-env")
txt = de.read_text(encoding="utf-8")

if '"Xiaomi Pad 5")' not in txt:
    anchor = '    *) profile= ;;'
    assert anchor in txt, "device-env model case anchor missing"
    txt = txt.replace(
        anchor,
        '    "Xiaomi Pad 5") profile=xiaomi-nabu ;;\n' + anchor,
        1,
    )

if "SM8150)" not in txt:
    soc_anchor = "    SM8250)"
    assert soc_anchor in txt, "device-env SM8250 case anchor missing"
    sm8150_case = """    SM8150)
        : "${ARMADA_LITTLE_CORES=0-3}"
        : "${ARMADA_BIG_CORES=4-7}"
        : "${ARMADA_PRIME_CORES=7}"
        : "${ARMADA_IRQ_CORES=0-3}"
        : "${ARMADA_GPU_STOCK_MAX_MHZ:=692}"
        ;;
"""
    txt = txt.replace(soc_anchor, sm8150_case + soc_anchor, 1)

de.write_text(txt, encoding="utf-8")

# Patch /usr/share/armada/power-profiles.conf with SM8150-AC (Snapdragon 860) underclock presets
pp = Path("/usr/share/armada/power-profiles.conf")
if pp.exists():
    ptxt = pp.read_text(encoding="utf-8")
    if "[underclock.SM8150.small]" not in ptxt:
        ptxt += """
[underclock.SM8150.small]
cpu_max_policy0=1785600
cpu_max_policy4=2227200
cpu_max_policy7=2553600

[underclock.SM8150.medium]
cpu_max_policy0=1785600
cpu_max_policy4=1939200
cpu_max_policy7=2246400

[underclock.SM8150.large]
cpu_max_policy0=1516800
cpu_max_policy4=1612800
cpu_max_policy7=1843200
"""
        pp.write_text(ptxt, encoding="utf-8")

dq = Path("/usr/share/gamescope-session-plus/device-quirks")
if dq.exists():
    dtxt = dq.read_text(encoding="utf-8")
    if "Xiaomi Pad 5" not in dtxt:
        dtxt += """
if [[ "$SYS_ID" == *"Xiaomi Pad 5"* || "$SYS_ID" == *"Pad 5"* ]]; then
  ORIENTATION=right
  CUSTOM_REFRESH_RATES=60,120
  OUTPUT_CONNECTOR='*,DSI-1'
  FAKE_OUTPUT_MM=236x148

  export STEAM_DISPLAY_REFRESH_LIMITS=60,120
  export STEAM_ENABLE_DYNAMIC_BACKLIGHT=1
fi
"""
        dq.write_text(dtxt, encoding="utf-8")
PY

# 5. Configure systemd units: enable nabu hardware + PPS fast-charge + SSH/USB-net;
#    mask handheld/bootc-only units that could interfere with Dual-Boot ESP/boot_a.
RUN set -eux; \
    mkdir -p /var/mnt/vendor/persist /boot/efi/EFI/armada; \
    systemctl enable \
        nabu-dsp-boot.service \
        nabu-tablet-mode.service \
        nabu-als-bridge.service \
        armada-nabu-ppsd.service \
        armada-nabu-isolator.service \
        armada-nabu-wifi-bdf.service \
        armada-usbgadget.service \
        sshd.service \
        NetworkManager.service \
        bluetooth.service \
        tqftpserv.service \
        rmtfs.service \
        hexagonrpcd-sdsp.service \
        hexagonrpcd-resume.service || true; \
    systemctl --global enable nabu-autobrightness.service 2>/dev/null || true; \
    for u in \
        pd-mapper.service \
        armada-esp-rename.service \
        armada-bootimg-sync.service \
        armada-update-reserve.service \
        armada-boot-hotkeys.service \
        armada-controller-type.service \
        armada-mtp.service \
        bootc-generic-growpart.service \
        bootc-fetch-apply-updates.timer \
        bootc-fetch-apply-updates.service \
        ostree-finalize-staged.service; do \
        systemctl mask "$u" 2>/dev/null || true; \
    done

# 6. Build Unified Kernel Image (UKI: vmlinuz + dracut initramfs + sm8150-xiaomi-nabu.dtb + cmdline)
RUN set -eux; \
    KVER="$(tr -d '\r\n' < /tmp/kernel-release.txt)"; \
    /usr/libexec/nabu/nabu-uki-regenerate "${KVER}"; \
    ls -lh /boot/efi/EFI/armada/armada-nabu.efi; \
    rm -f /tmp/kernel-release.txt
