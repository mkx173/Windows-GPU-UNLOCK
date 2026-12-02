/* GPL-2.0-only. Pre-step for the headless USB unlock with a monitor on the AMD iGPU (Granite Ridge 1002:13c0).
 *
 * With HDMI connected, the only firmware difference from the unplugged (working) state is one handle:
 * the AMD GOP driver's display child (GOP + TextOut + EDID) and its console/EDID consumers. This
 * disconnects the iGPU's child controllers, then starts the unchanged unlock wrapper. On the tested AMI
 * firmware, removing the last child also stopped the AMD GOP driver on the iGPU (unplugged keeps it bound
 * with zero children); the iGPU is outside the unlock's checked graph. It touches no NVIDIA device and
 * writes nothing but its own log. If anything is unexpected it still starts the wrapper, whose own checks
 * refuse safely (as they did with HDMI connected).
 *
 * Stick layout: \EFI\BOOT\BOOTX64.EFI = this; \EFI\WindowsGPUUnlock\HEADLESS.EFI = the repo's wrapper.
 * Log: \RTX3090-UNLOCK\PRESTEP.TXT (last boot only). */
#include <Uefi.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/DevicePath.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/PciIo.h>
#include <Protocol/GraphicsOutput.h>

#define IGPU_ID 0x13c01002U   /* ponytail: one iGPU ID; a different CPU/iGPU needs this changed */

static EFI_SYSTEM_TABLE *T; static EFI_BOOT_SERVICES *B;
static EFI_GUID LoadedGuid = EFI_LOADED_IMAGE_PROTOCOL_GUID, DpGuid = EFI_DEVICE_PATH_PROTOCOL_GUID,
  FsGuid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, PciGuid = EFI_PCI_IO_PROTOCOL_GUID, GopGuid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
static CHAR16 Buf[4096]; static UINTN Bn;

static void Out(const CHAR16 *s) {
  for (const CHAR16 *p = s; *p; p++) if (Bn < 4095) Buf[Bn++] = *p;
  T->ConOut->OutputString(T->ConOut, (CHAR16 *)s);
}
static void Hex(UINT64 v) {
  CHAR16 s[19]; int n = 0, on = 0; s[n++] = L'0'; s[n++] = L'x';
  for (int i = 15; i >= 0; i--) { int d = (v >> (i * 4)) & 15; if (d || on || !i) { s[n++] = L"0123456789abcdef"[d]; on = 1; } }
  s[n] = 0; Out(s);
}
static void Kv(const CHAR16 *k, UINT64 v) { Out(k); Hex(v); Out(L"\r\n"); }

/* Count GOP handles whose device path begins with the iGPU's path (its display children). */
static UINTN IgpuGops(EFI_DEVICE_PATH_PROTOCOL *igpu) {
  UINTN plen = 0, count = 0, hits = 0; EFI_HANDLE *h = NULL;
  for (EFI_DEVICE_PATH_PROTOCOL *p = igpu; p->Type != END_DEVICE_PATH_TYPE; p = (VOID *)((UINT8 *)p + (p->Length[0] | p->Length[1] << 8))) plen += p->Length[0] | p->Length[1] << 8;
  if (B->LocateHandleBuffer(ByProtocol, &GopGuid, NULL, &count, &h) != EFI_SUCCESS) return 0;
  for (UINTN i = 0; i < count; i++) {
    EFI_DEVICE_PATH_PROTOCOL *dp = NULL; int same = 1;
    if (B->HandleProtocol(h[i], &DpGuid, (VOID **)&dp) != EFI_SUCCESS || !dp) continue;
    for (UINTN j = 0; j < plen; j++) if (((UINT8 *)dp)[j] != ((UINT8 *)igpu)[j]) { same = 0; break; }
    hits += same;
  }
  B->FreePool(h); return hits;
}

static void SaveLog(EFI_HANDLE dev) {
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = NULL; EFI_FILE_PROTOCOL *root = NULL, *f = NULL;
  if (B->HandleProtocol(dev, &FsGuid, (VOID **)&fs) != EFI_SUCCESS || fs->OpenVolume(fs, &root) != EFI_SUCCESS) return;
  /* last run only: delete any previous log, then create */
  if (root->Open(root, &f, L"\\RTX3090-UNLOCK\\PRESTEP.TXT", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0) == EFI_SUCCESS) f->Delete(f);
  if (root->Open(root, &f, L"\\RTX3090-UNLOCK\\PRESTEP.TXT", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0) == EFI_SUCCESS) {
    UINTN n = Bn * 2; f->Write(f, &n, Buf); f->Flush(f); f->Close(f);
  }
  root->Close(root);
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE Image, EFI_SYSTEM_TABLE *St) {
  T = St; B = St->BootServices; EFI_STATUS s;
  B->SetWatchdogTimer(0, 0, 0, NULL);
  Out(L"\r\nPRESTEP: detach AMD iGPU display child, then start the unlock wrapper. NVIDIA untouched.\r\n");

  /* 1. the single AMD iGPU */
  EFI_HANDLE *h = NULL, igpu = NULL; UINTN count = 0, found = 0;
  s = B->LocateHandleBuffer(ByProtocol, &PciGuid, NULL, &count, &h);
  for (UINTN i = 0; s == EFI_SUCCESS && i < count; i++) {
    EFI_PCI_IO_PROTOCOL *io = NULL; UINT32 id = 0, cls = 0;
    if (B->HandleProtocol(h[i], &PciGuid, (VOID **)&io) != EFI_SUCCESS) continue;
    if (io->Pci.Read(io, EfiPciIoWidthUint32, 0, 1, &id) != EFI_SUCCESS || id != IGPU_ID) continue;
    if (io->Pci.Read(io, EfiPciIoWidthUint32, 8, 1, &cls) != EFI_SUCCESS || (cls >> 24) != 3) continue;
    igpu = h[i]; found++;
  }
  if (h) B->FreePool(h);
  Kv(L"igpu-found=", found);
  EFI_DEVICE_PATH_PROTOCOL *ipath = NULL;
  if (found == 1 && B->HandleProtocol(igpu, &DpGuid, (VOID **)&ipath) == EFI_SUCCESS && ipath) {
    Kv(L"igpu-gop-children-before=", IgpuGops(ipath));
    /* 2. its child controllers = handles the AMD GOP driver opened PciIo BY_CHILD_CONTROLLER for */
    EFI_OPEN_PROTOCOL_INFORMATION_ENTRY *e = NULL; UINTN n = 0;
    EFI_HANDLE kids[8]; UINTN nk = 0;
    if (B->OpenProtocolInformation(igpu, &PciGuid, &e, &n) == EFI_SUCCESS) {
      for (UINTN i = 0; i < n && nk < 8; i++) {
        if (!(e[i].Attributes & EFI_OPEN_PROTOCOL_BY_CHILD_CONTROLLER)) continue;
        int dup = 0; for (UINTN j = 0; j < nk; j++) dup |= kids[j] == e[i].ControllerHandle;
        if (!dup) kids[nk++] = e[i].ControllerHandle;
      }
      B->FreePool(e);
    }
    Kv(L"igpu-children=", nk);
    /* 3. stop only those children (the firmware may then stop the AMD driver on the iGPU as well) */
    for (UINTN i = 0; i < nk; i++) Kv(L"disconnect-child status=", B->DisconnectController(igpu, NULL, kids[i]));
    Kv(L"igpu-gop-children-after=", IgpuGops(ipath));
  }

  /* 4. start the unchanged wrapper from this stick; its own checks decide everything else */
  EFI_LOADED_IMAGE_PROTOCOL *li = NULL; EFI_DEVICE_PATH_PROTOCOL *dev = NULL;
  s = B->HandleProtocol(Image, &LoadedGuid, (VOID **)&li);
  if (s == EFI_SUCCESS) s = B->HandleProtocol(li->DeviceHandle, &DpGuid, (VOID **)&dev);
  static const CHAR16 name[] = L"\\EFI\\WindowsGPUUnlock\\HEADLESS.EFI";
  UINT8 *path = NULL; UINTN dlen = 0;
  if (s == EFI_SUCCESS) {
    for (EFI_DEVICE_PATH_PROTOCOL *p = dev; p->Type != END_DEVICE_PATH_TYPE; p = (VOID *)((UINT8 *)p + (p->Length[0] | p->Length[1] << 8))) dlen += p->Length[0] | p->Length[1] << 8;
    UINTN node = 4 + sizeof(name);
    s = B->AllocatePool(EfiBootServicesData, dlen + node + 4, (VOID **)&path);
    if (s == EFI_SUCCESS) {
      for (UINTN i = 0; i < dlen; i++) path[i] = ((UINT8 *)dev)[i];
      EFI_DEVICE_PATH_PROTOCOL *f = (VOID *)(path + dlen);
      f->Type = MEDIA_DEVICE_PATH; f->SubType = MEDIA_FILEPATH_DP; f->Length[0] = (UINT8)node; f->Length[1] = (UINT8)(node >> 8);
      for (UINTN i = 0; i < sizeof(name); i++) ((UINT8 *)f)[4 + i] = ((const UINT8 *)name)[i];
      EFI_DEVICE_PATH_PROTOCOL *end = (VOID *)(path + dlen + node);
      end->Type = END_DEVICE_PATH_TYPE; end->SubType = END_ENTIRE_DEVICE_PATH_SUBTYPE; end->Length[0] = 4; end->Length[1] = 0;
    }
  }
  EFI_HANDLE wrapper = NULL;
  if (s == EFI_SUCCESS) s = B->LoadImage(FALSE, Image, (EFI_DEVICE_PATH_PROTOCOL *)path, NULL, 0, &wrapper);
  Kv(L"wrapper-load status=", s);
  if (li) SaveLog(li->DeviceHandle);
  if (s != EFI_SUCCESS) { Out(L"Wrapper not started; returning to the firmware boot order.\r\n"); return EFI_NOT_STARTED; }
  return B->StartImage(wrapper, NULL, NULL);   /* on its refusal the wrapper returns here; the firmware then boots Windows */
}
