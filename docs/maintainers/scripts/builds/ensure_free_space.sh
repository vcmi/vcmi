#!/bin/bash

# Ensures that used space on drive that contains this directory stays below 90%
# Oldest builds will be automatically removed to make space for new uploads

# Base directory that needs free space
TARGET_DIR="/home/downloader/www/branch"
# Exlude master builds (releases) from auto-removal
EXCLUDE_DIR="/home/downloader/www/branch/master/*"
# Arbitrary threshold, can be adjusted
USAGE_THRESHOLD=90

while true; do
    USAGE=$(df "$TARGET_DIR" | awk 'NR==2 {print int($5)}')
    echo "Current disk usage of $TARGET_DIR is: $USAGE%"

    if [[ $USAGE -le $USAGE_THRESHOLD ]]; then
        echo "Disk usage is below threshold ($USAGE% <= $USAGE_THRESHOLD%)"
        break
    fi

    # Whole days are deleted, so that builds of a CI run are removed together with its build manifest
    DAY=$(find "$TARGET_DIR" -type f ! -path "$EXCLUDE_DIR" -printf '%TF\n' | sort | head -n 1)

    if [[ -z "$DAY" ]]; then
        echo "No deletable files remain; usage still $USAGE%"
        break
    fi

    echo "Deleting builds uploaded on $DAY"
    # No file is older than DAY, so everything before the next midnight is from DAY
    find "$TARGET_DIR" -type f ! -path "$EXCLUDE_DIR" ! -newermt "$(date -d "$DAY + 1 day" +%F)" -print -delete || break
done
