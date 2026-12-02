# iGPU-display pre-step for the headless USB LOCAL route

The headless USB route requires the RTX to own the only physical GOP. With a monitor on the
motherboard (AMD iGPU) output, the firmware also starts the iGPU's GOP, and the wrapper refuses before
any GPU change (`console-prepare-preflight status=0x8000000000000003`, EFI_UNSUPPORTED), then hands back
to the firmware boot order. Unplugging the iGPU cable at every cold boot avoids it. On the tested board
no BIOS option did (`Initiate Graphic Adapter = PEG`, `HybridGraphics` on or off).

`prestep.c` is a small EFI application that runs first, detaches the iGPU's display child, and then
starts the **unchanged** wrapper. The wrapper, child, profile and every runtime check stay as built by
`research/profile/new-machine.ps1`.

## What differs with the iGPU cable connected

`graphdiff.py` compares the first console graph of two wrapper logs (`HLSnnnnnn.TXT`), naming handles
by device path or image path. Between the successful unplugged run and the refused connected run, the
only difference is one handle: the AMD GOP driver's display child
`PciRoot(0)/Pci(0x8,0x1)/Pci(0,0)/AcpiAdr(0x80010303)` (GOP, TextOut, EDID protocols), opened by the
graphics console, the console splitter and the AMI EDID driver. The AMD GOP driver itself is bound to
the iGPU in both runs (with zero children when unplugged).

## What the pre-step does

1. Find exactly one PCI display controller with ID `1002:13c0` (Granite Ridge iGPU; hard-coded).
2. Collect the handles it opened the iGPU's `PciIo` for `BY_CHILD_CONTROLLER`, and
   `DisconnectController(iGPU, NULL, child)` each one. The firmware stops the consumers first.
3. Load `\EFI\WindowsGPUUnlock\HEADLESS.EFI` from the same stick and `StartImage` it.
4. Write `\RTX3090-UNLOCK\PRESTEP.TXT` (last boot only) before starting the wrapper.

It never opens an NVIDIA device, writes no NVRAM variables and changes no boot settings. If the iGPU
is missing, the disconnect fails or the wrapper cannot load, the pre-step still starts the wrapper or
returns `EFI_NOT_STARTED`. The wrapper's own checks then refuse, as they do without the pre-step.

On the tested AMI firmware, removing the last child also stopped the AMD GOP driver on the iGPU, so the
state is not identical to "unplugged" (the driver is unbound instead of bound with zero children). The
iGPU is outside the unlock's checked graph. The only other graph difference is the wrapper's own
image handle, now loaded from `\EFI\WindowsGPUUnlock\`. Windows' AMD driver initializes the iGPU as usual.

## Stick layout and build

Stage the LOCAL package with `new-machine.ps1 -StageUnlock` (or `stage-usb.ps1`) first, then:

| Path | Content |
|---|---|
| `EFI\BOOT\BOOTX64.EFI` | this pre-step |
| `EFI\WindowsGPUUnlock\HEADLESS.EFI` | the staged wrapper, moved unchanged from `EFI\BOOT\BOOTX64.EFI` |
| `EFI\WindowsGPUUnlock\UNLOCK-HEADLESS.EFI` | the staged child, unchanged |

Restaging overwrites `BOOTX64.EFI`; move the wrapper and copy the pre-step again afterwards.

```powershell
$b='C:\TOOLS\LLVM20\bin'; $e='deps\edk2\MdePkg\Include'
& $b\clang.exe -target x86_64-pc-windows-msvc -std=c11 -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone -fshort-wchar -Os -Wall -Wextra -Werror -I $e -I $e\X64 -c research\igpu-prestep\prestep.c -o prestep.obj
& $b\clang.exe -target x86_64-pc-windows-msvc -std=c11 -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone -fshort-wchar -Os -I $e -I $e\X64 -c internal-boot\efi_runtime.c -o rt.obj
& $b\lld-link.exe /nologo /nodefaultlib /subsystem:efi_application /entry:efi_main /machine:x64 /base:0 /dynamicbase /nxcompat /timestamp:0 /out:PRESTEP.EFI prestep.obj rt.obj
```

With clang/lld 20.1.8 this produced `PRESTEP.EFI` of 4608 bytes, SHA-256
`7e5cf8bea29169622b7974d7b8dce7520c927a078756d546a2264dc2f706072c`.

## Recorded hardware result (one machine, one boot)

| Item | Value |
|---|---|
| Board / BIOS | MSI MPG B850 EDGE TI WIFI (MS-7E62) / 1.A64, AMI |
| CPU / iGPU | Ryzen 9 9950X3D / `1002:13c0`, subsystem `1462:7e62` |
| GPU | Colorful RTX 3090 24GB, `10de:2204` / `7377:1401`, VBIOS 94.02.26.48.48, nvgop `60009` |
| Windows / driver | Windows 11 26300 / NVIDIA 621.01 |
| Display | One monitor on both inputs: DP to the RTX, HDMI to the iGPU (Windows desktop on the iGPU only) |
| Base commit | `88961cc79ff0baf907c8f5b00d42ab0064496f01`, LOCAL profile `LOCAL-220410de-14017377-b9bac85c` (22/22 host jobs) |
| Wrapper / child | `6a6f5ad3…70a8` / `f0cb76a1…6927` |

Without the pre-step: HDMI unplugged gave `FINAL status=0 attempted=1 clean=1`; HDMI connected was
refused twice before any GPU change. With the pre-step and HDMI connected: `igpu-children=0x1`,
`disconnect-child status=0x0`, `igpu-gop-children-after=0x0`, all preflights 0, `verify-complete`,
pre-FLR `SS0=0x88888888 SS1=0x8`, `FINAL status=0 attempted=1 clean=1`, Windows returned on the iGPU display.

Measurements on this machine (PyTorch 2.6 / CUDA 12.6 in WSL2, same driver, no display on the RTX,
FP32 accumulation, reduced-precision reduction off; HDMI-unplugged unlock, then a BF16 spot check
after the pre-step boot):

| Workload | Locked | Unlocked |
|---|---:|---:|
| BF16 GEMM n=4096 / 8192, TFLOPS | 71.2 / 74.1 | 121.7 / 121.7 (123.1 after the pre-step boot) |
| FP16 GEMM n=4096 / 8192 | 70.7 / 72.9 | 118.8 / 117.3 |
| TF32 GEMM n=4096 / 8192 | 35.2 / 39.5 | 59.4 / 65.4 |
| FP32 GEMM n=4096 / 8192 | 24.5 / 25.7 | 24.7 / 25.8 |
| Qwen3-VL-8B bf16 + FA2, 64 frames (14,578 tokens) prefill + 8 tokens, s | 5.27 | 3.51 |
| Same, 64 caption lines (4,426 tokens), s | 1.13 | 0.75 |
| Decode, 256 tokens, tok/s | 27.9 | 28.7 |

Both model runs sit at the 370 W power limit; SM clock falls from ~1890 to ~1680 MHz when unlocked.

This is one boot on one machine. It is not upstream-reviewed, does not change LOCAL admission, and
does not establish repeated-boot stability. Another iGPU needs `IGPU_ID` changed and its own graph diff.

## Other notes from this setup

- The pinned nvidia-utils URL in the upstream firmware tool (`archive.cachyos.org/.../nvidia-utils-610.43.03-1-x86_64_v3.pkg.tar.zst`)
  now returns a placeholder HTML page. `gsp_ga10x.bin` with the pinned size and SHA-256 is also in NVIDIA's
  `NVIDIA-Linux-x86_64-610.43.03.run` (zstd payload from line `skip`, `firmware/gsp_ga10x.bin`). The v67 image
  is generated from constants and the other three assets come from the kernel-module source, as documented.
- With a monitor on both GPUs, the firmware menu and all EFI output appear only on the RTX input.
- In Windows PowerShell 5.1, `new-machine.ps1 *>&1 | Tee-Object` turns the Python test runner's stderr into
  a terminating error. Run it without redirection (or use `Start-Transcript`).
