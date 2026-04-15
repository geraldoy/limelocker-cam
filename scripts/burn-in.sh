#!/usr/bin/env bash
# burn-in.sh — Standalone native test burn-in
# Usage: ./scripts/burn-in.sh [iterations]
# Default: 10 iterations (same as CI)

set -e

ITERS=${1:-10}
PASS=0
FAIL=0

echo ""
echo "🔥 LimeLocker-Cam — Native Test Burn-In"
echo "   Iterations: $ITERS"
echo ""

for i in $(seq 1 "$ITERS"); do
  printf "  [%2d/%d] " "$i" "$ITERS"
  if pio test -e native_test --without-building 2>/dev/null | grep -q "succeeded"; then
    PASS=$((PASS + 1))
    echo "✅ PASS"
  else
    # Fall back to full run if --without-building not supported
    if pio test -e native_test 2>&1 | grep -q "succeeded"; then
      PASS=$((PASS + 1))
      echo "✅ PASS"
    else
      FAIL=$((FAIL + 1))
      echo "❌ FAIL"
      echo ""
      echo "Burn-in FAILED on iteration $i. Test suite may be non-deterministic."
      echo "Run: pio test -e native_test -vvv for details"
      exit 1
    fi
  fi
done

echo ""
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo "  Burn-In Complete: $PASS/$ITERS passed"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
