## Check both reports on the host

Save the dedicated sample logcat and the CTS runner's complete terminal
transcript including BEGIN_QPA and END_QPA. From this directory, run

```sh
python3 verify.py "$PRIVATE/pvsample.log" "$PRIVATE/vkcts.timeline"
```

Omit the second argument to check only the independent sample.
The script accepts the pinned Adreno 530 test configuration. It requires
a matching mode and driver update for every batch. The CTS check requires
all 63 unique case names, with success for every supported draw. A missing
case, unexpected unsupported result, duplicate record or wrong pixel fails
the check. It does not interpret other groups or vendors.
