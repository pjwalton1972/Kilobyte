#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
for t in irq nmi cia1tb123 cia2tb123 cia1pb6 cia1pb7 cia2pb6 cia2pb7 cia1tab loadth cnto2 icr01 imr flipos oneshot cntdef cia1ta cia1tb cia2ta cia2tb; do
  out=$(TMO=${TMO:-1500} ./lorenz /home/claude/dl/jsbeeb/tests/suite/bin $t 1 2>&1)
  if echo "$out" | grep -q " ok " && ! echo "$out" | grep -q "FAIL\|TIMEOUT"; then echo "$t ok"; else echo "$t FAIL"; echo "$out" | grep "|" | tail -n +6 | head -${LINES:-6}; fi
done
