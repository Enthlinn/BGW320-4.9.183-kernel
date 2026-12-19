#!/usr/bin/env python3
"""Generate the BGW320-505 4.19 RDPA production DTB from the vendor runtime DTB.

Vendor runtime DTB (work/fw-probe/dtbs/3175_bgw320_505.dtb) carries all board
nodes required by the built-in BCM drivers (brcm-legacy, pmc, ...), but it
describes the vendor 4.1 boot environment:
  * 128 MiB /memory           -> patch to 1 GiB (0x40000000)
  * CPU enable-method "psci"  -> patch to "spin-table" + cpu-release-addr
  * psci / firmware (optee)   -> remove (not present under CFE TFTP boot)
  * buttons node              -> status = "disabled" (avoid probing in this
                                 test payload; can be re-enabled later)

Requires dtc.  The generated prebuilt/96858-rdpa419.dtb is embedded in the
rootfs OS container together with vmlinux.lz.

usage: scripts/mkdtb_rdpa.py [--base <vendor.dtb>] [--out <out.dtb>]
"""
import argparse, re, subprocess, sys, tempfile, os

_HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_BASE = os.path.normpath(os.path.join(_HERE, "..", "prebuilt", "vendor-dtb", "3175_bgw320_505.dtb"))
DEFAULT_OUT = os.path.normpath(os.path.join(_HERE, "..", "prebuilt", "96858-rdpa419.dtb"))


def strip_node(text, name, tabs=1):
    """Remove a top-level node block (indented by `tabs` tabs) from dtc output."""
    lines = text.splitlines(keepends=True)
    out = []
    i = 0
    pat = re.compile(r"^\t{%d}%s\s*\{" % (tabs, re.escape(name)))
    while i < len(lines):
        if pat.match(lines[i]):
            level = 0
            j = i
            while j < len(lines):
                level += lines[j].count("{") - lines[j].count("}")
                if level == 0:
                    j += 1
                    break
                j += 1
            # also drop trailing blank line following the node
            if j < len(lines) and lines[j].strip() == "":
                j += 1
            i = j
            continue
        out.append(lines[i])
        i += 1
    return "".join(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", default=DEFAULT_BASE)
    ap.add_argument("--out", default=os.path.normpath(DEFAULT_OUT))
    a = ap.parse_args()

    dts = subprocess.check_output(["dtc", "-I", "dtb", "-O", "dts", a.base],
                                  stderr=subprocess.DEVNULL).decode()

    # 1. memory size: vendor DTB uses 128 MiB, BGW320-505 has 1 GiB
    m = re.search(r"(\tmemory\s*\{[^}]*?reg\s*=\s*<)[^>]*(>;)", dts, re.S)
    if not m:
        sys.exit("memory node not found in base DTB")
    dts = dts[:m.start()] + m.group(1) + "0x00 0x00 0x00 0x40000000" + m.group(2) + dts[m.end():]

    # 1b. CFE does NOT patch dt_reserved_cma (it only patches the legacy
    # dt_reserved_fpm_pool/rnr_tbls/dhdN nodes which this 5.04 DTB lacks).
    # Under CONFIG_BCM_CMA_RSVMEM=y the kernel needs a valid reg here: reserve
    # the top 180 MiB (0x34c00000..0x40000000), same as the vendor/stage2 DTS.
    # plat_rsvmem then carves rdp1 (128M FPM), rdp2 (8M RNR) from this CMA.
    m = re.search(r"(\tdt_reserved_cma\s*\{[^}]*?reg\s*=\s*<)[^>]*(>;)", dts, re.S)
    if not m:
        sys.exit("dt_reserved_cma node not found in base DTB")
    if not re.search(r"\talign\s*=", dts[m.start():m.end()]):
        # no align property in vendor DTB
        pass
    dts = dts[:m.start()] + m.group(1) + "0x00 0x34c00000 0x00 0xb400000" + m.group(2) + dts[m.end():]

    # 1c. FPM pool size: production NVRAM FPM_POOL=128 MiB (vendor DTB has
    # 32 MiB default). rdp_get_init_params wants fpm_pool_size >= buf_size*TOKENS.
    def set_rsvd_size(text, node, size_hex):
        pat = re.compile(r"(\t+%s\s*\{[^}]*?rsvd-size\s*=\s*<)[^>]*(>;)" % re.escape(node), re.S)
        mm = pat.search(text)
        if not mm:
            sys.exit("rsvd-size node %s not found" % node)
        return text[:mm.start()] + mm.group(1) + size_hex + mm.group(2) + text[mm.end():]
    dts = set_rsvd_size(dts, "dt_reserved_rdp1", "0x8000000")

    # 2. remove psci and firmware(optee) nodes
    dts = strip_node(dts, "psci")
    dts = strip_node(dts, "firmware")

    # 3. CPU enable-method -> spin-table (vendor already has cpu-release-addr=0xfff8)
    dts = dts.replace('enable-method = "psci";', 'enable-method = "spin-table";')

    # 4. buttons node disabled
    dts = re.sub(r'(\tbuttons\s*\{\s*\n\t\tcompatible = "brcm,buttons";\n)',
                 r'\1\t\tstatus = "disabled";\n', dts, count=1)

    # sanity checks
    assert 'enable-method = "spin-table";' in dts
    assert dts.count('enable-method = "spin-table";') == 4
    assert 'compatible = "arm,psci' not in dts
    assert 'optee' not in dts
    assert '0x40000000' in dts
    assert '0x34c00000' in dts
    assert '0x8000000' in dts

    with tempfile.NamedTemporaryFile("w", suffix=".dts", delete=False) as f:
        f.write(dts)
        tmp = f.name
    try:
        os.makedirs(os.path.dirname(a.out), exist_ok=True)
        subprocess.check_call(["dtc", "-I", "dts", "-O", "dtb", "-o", a.out, tmp],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    finally:
        os.unlink(tmp)
    print("wrote %s (%d B)" % (a.out, os.path.getsize(a.out)))


if __name__ == "__main__":
    main()
