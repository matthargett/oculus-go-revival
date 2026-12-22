# Continue framework startup past the battery service

On the [composer profile](COMPOSER.md), Package Manager scans its
applications and the system server reaches BatteryService. Startup fails
with NoSuchElementException because there is no default IHealth service.

Use the same temporary recovery procedure, with two extra options.

* Pass `--health` to stage_display.py in place of its `--composer` option.
  This produces a separate read-only vendor image. Use that image as
  display.sqfs on the guest and as the builder's allocator input.
* Add `--health` to lineage_lab.py alongside `--composer --zygote` and
  the existing framework, KGSL, allocator and suspend-service paths.
  Leave the independent reboot timer enabled.

This volume contains the stock HIDL 2.0 battery service, two interface
libraries and the corresponding manifest entry. Only the donor's graphics
and health entries are present. The 11,669,504-byte volume is hashed on
both sides. The previous vendor image profiles rebuilt byte for byte.

The service runs as UID 1000. The Pacific development kernel deliberately
excludes the main fuel gauge, charger, UFS and persistent partitions.
The service has read-only access to power supply sysfs. It reports a
missing capacity source and cannot save calibration to persist. It is
unsuitable for battery-level or charging decisions. Use short guarded
runs from a charged stock headset and check the battery in stock Android.
Do not add a fake charge reading.

The service registered as android.hardware.health@2.0::IHealth/default.
The framework started BatteryService, UsageStatsService, WebViewUpdateService
and RollbackManagerService. RollbackStore then crashed trying to enumerate
a missing directory. The lab now creates the rollback and first-boot
directories from the pinned init.rc on anonymous /data only.

The next boot advanced to 92 registered Binder services. Activity,
package, permission and window all registered, and wm reported the
physical 1440×2560 display. A package list query returned 133 entries.
The guest was still waiting for artd, storaged and vold. All three
Prism install requests failed inside StorageManagerService.allocateBytes,
which lacked its PackageManagerInternal reference. No application was
installed by these requests. The system did not report boot completion.
