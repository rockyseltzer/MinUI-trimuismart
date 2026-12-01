#!/bin/sh
# Search, from the launcher's main menu. minui.elf queues this and exits; we
# read a query with the on-screen keyboard and leave it in
# /tmp/minui_search_query. When minui.elf starts again it shows the matching
# games as "Search Results" (see getSearchResults in minui.c).
QUERY=/tmp/minui_search_query
LAST=/tmp/minui_search_last
OUT=/tmp/minui_search_out

rm -f "$QUERY" "$OUT"
if minui-keyboard --title "Search" --initial-value "$(cat "$LAST" 2>/dev/null)" --write-location "$OUT" &&
    [ -s "$OUT" ]; then
    cp "$OUT" "$LAST"
    mv -f "$OUT" "$QUERY"
fi
rm -f "$OUT"
