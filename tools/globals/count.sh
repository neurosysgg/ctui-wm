#!/bin/sh
# count mutable data/bss objects per object file under a dir
for o in $(find "$1" -name '*.o' | sort); do
  n=$(objdump -t "$o" | awk '$0 ~ /O \.(data|bss)/ && $0 !~ /\.data\.rel\.ro/' | grep -v '\.rel\.ro' | wc -l)
  [ "$n" -gt 0 ] && echo "$n $o"
done
