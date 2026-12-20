# Preserve a partial capture without guessing frame IDs

Run [the strict join](DEADLINES.md) first. If a layer row has no
matching acquire timestamp, use this secondary report to identify the
verified spans on either side. Report rejected rows and full-window
presentation gaps alongside the span results.

```sh
python3 -B -m unittest test_verified_spans
python3 -B verified_spans.py "$run/subpass.log" "$run/timeline-subpass" \
    --trace "$run/trace2" --trace-log "$run/trace-log"
```

`full_layer_missing_slots` uses the original SurfaceFlinger intervals.
`verified_missing_slots` covers only adjacent presentations inside
contiguous spans with exact ready-fence matches. A span endpoint never
joins directly to the next span. The report separately counts exclusions
where the desired timestamp also appears in the ready column. Such
equality does not prove the origin of a mismatch.

The optional filtered trace still has to pass the ring and byte checks.
Only spans with overlapping layer markers include commit details.
With at least one matched marker, `whole_trace_gpu` covers the entire
trace, including posts outside verified spans. GPU queue matching uses the
worker's pose and swap timestamps, independently of the layer's ready
column. Do not treat these GPU totals as counts of presented frames.
