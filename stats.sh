#!/bin/bash

# stats.sh: prints a status page for the TRMNL. `make serve` runs it for
# every request the device makes.
{
  printf '\033[1m%s\033[0m  %s\n\n' "$(hostname)" "$(date '+%a %d %b %H:%M')"
  uptime
  echo
  free -h
  echo
  df -h / /home
  echo
  ps -eo pcpu,pmem,comm --sort=-pcpu | head -6
} | cut -c1-80                             # trim to the 80 columns of the screen
