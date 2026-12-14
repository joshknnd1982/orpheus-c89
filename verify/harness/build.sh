#!/bin/sh
gcc -m32 -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -nostdlib -static -no-pie -O1 -g -Wall -Wno-unused-function -Wno-misleading-indentation -mno-sse start.S rt.c harness.c -o ref 2>&1 | grep -v -E "GNU-stack|NOTE: This" ; test -x ref
