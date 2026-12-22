# Software KeyMint for the Android 14 RAM guest

The guest exposed no Keymaster HAL. Keystore2 aborted during startup
and a later call to `IKeystoreService.asBinder()` crashed system_server.
The optional registrar starts the signed framework's existing software
implementation. It registers `IKeyMintDevice/default`, the Binder name
expected by [Android 14 keystore2](https://android.googlesource.com/platform/system/security/+/refs/heads/android14-release/keystore2/src/globals.rs).
The default instance name conveys no hardware assurance.

The [AOSP reference service](https://android.googlesource.com/platform/hardware/interfaces/+/refs/heads/android14-release/security/keymint/aidl/default/service.cpp)
uses `SecurityLevel::SOFTWARE`. This target calls the same
[software constructor](https://android.googlesource.com/platform/system/keymaster/+/refs/heads/android14-release/ng/AndroidKeyMintDevice.cpp)
through the donor's factory and obtains its Binder through the generated
AIDL serializer. It relies on the donor's platform C++ ABI. The stock
keystore daemon uses a private tmpfs database that disappears on reboot.
There is no TEE, StrongBox, secure clock, remote provisioning or
Gatekeeper HAL here. Starting gatekeeperd alone cannot supply one.
Keep real credentials and private data out of this experiment.

## Reproduce

Follow [the activity profile](../ACTIVITIES.md) and build the host
registrar in a new private output directory. Use the same verified
`--services --metadata` SquashFS. Set `TOOL` to the NDK
30.0.16248370 LLVM bin directory and put `unsquashfs` on PATH.

```sh
bash ram-keymint/build.sh "$FRAMEWORK_SQFS" "$OUT"
```

The build hashes the full framework volume, checks the four extracted
link inputs and removes the temporary copies. Pass
`--software-keymint "$OUT/ram-keymint"` alongside `--activities` to
`lineage_lab.py`. Its digest checks cover the executable and the merged
audio and KeyMint VINTF manifest. The optional flag requires no new
upload. Only use the temporary RAM boot path.

## Checks

* Reject a wrong framework digest, a modified registrar and an invocation
  without `--activities`. Compare ramdisks with and without the flag.
  Only fwlab, the registrar and its VINTF manifest should differ.
* Before dropping privileges, the launcher checks the tmpfs mount and
  absence of QSEE and physical disk nodes. The software service runs as
  UID and GID 1017 without supplementary groups. The guest loop directory
  stays root-owned mode 0700. An unprivileged lookup of a child returns
  EACCES even if it is absent, so the registrar checks the directory itself.
* Look for `PacificSoftKeyMint` with registration status 0 and keystore2's
  successful service registration. In the guest check Binder for
  `android.hardware.security.keymint.IKeyMintDevice/default` and
  `android.system.keystore2.IKeystoreService/default`. Registration alone
  cannot establish whether a cryptographic operation succeeds.

## Measured on Go

On a 4.4.302 RAM boot the registrar returned status 0. Keystore2 read the
merged manifest, completed shared-secret negotiation, registered its
service and joined the Binder thread pool. Gatekeeperd reported no
Gatekeeper device and keystore2 reported no StrongBox.

The daemon logged version 300 for the `TRUSTED_ENVIRONMENT` lookup.
[Keystore2 uses that lookup to select the default instance](https://android.googlesource.com/platform/system/security/+/refs/heads/android14-release/keystore2/src/globals.rs).
The registrar explicitly constructs the software implementation. This
test established service startup only. It did not test key operations,
attestation or user authentication.
