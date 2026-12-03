#!/usr/bin/env bash
# Efficiency-audit tool: inbound display-line rate from GrayDR session logs.
# Reports lines, wall span, mean lines/sec, and the busiest 1-second window.
for f in "$@"; do
  awk '
    match($0, /^\[[0-9][0-9]:[0-9][0-9]:[0-9][0-9]\.[0-9][0-9][0-9]\]/) {
      h=substr($0,2,2); m=substr($0,5,2); s=substr($0,8,2); ms=substr($0,11,3)
      sec=h*3600+m*60+s; tt=sec+ms/1000
      if (first=="") first=tt
      last=tt; n++
      bucket[sec]++
      if (bucket[sec]>peak) peak=bucket[sec]
    }
    END{
      span=last-first
      if (span<=0) span=1
      printf "lines=%d span_s=%.1f mean_lps=%.2f peak_lps=%d  %s\n",
             n, span, n/span, peak, FILENAME
    }' "$f"
done
