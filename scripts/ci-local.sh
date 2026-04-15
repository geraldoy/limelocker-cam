#!/usr/bin/env bash
# ci-local.sh — Mirror the GitHub Actions CI pipeline locally
# Usage: ./scripts/ci-local.sh [--skip-build] [--burn-in N]
#
# Stages (same as .github/workflows/ci.yml):
#   1. build-check  — compile both boards
#   2. native-tests — run all 46 native tests
#   3. burn-in      — repeat tests N times (default: 3, CI uses 10)
#
# Requirements: PlatformIO installed (pip install platformio)

set -e

SKIP_BUILD=false
BURN_IN_ITERS=3
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m'

for arg in "$@"; do
  case $arg in
    --skip-build) SKIP_BUILD=true ;;
    --burn-in=*) BURN_IN_ITERS="${arg#*=}" ;;
  esac
done

echo ""
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo "  LimeLocker-Cam — Local CI Pipeline"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo ""

# ---- Stage 1: Build check ----
if [ "$SKIP_BUILD" = false ]; then
  echo -e "${YELLOW}▶ Stage 1: Build Check${NC}"
  echo "  Building esp32cam..."
  pio run -e esp32cam || { echo -e "${RED}✗ esp32cam build FAILED${NC}"; exit 1; }
  echo "  Building tcamera_plus..."
  pio run -e tcamera_plus || { echo -e "${RED}✗ tcamera_plus build FAILED${NC}"; exit 1; }
  echo -e "${GREEN}✓ Build check passed${NC}"
  echo ""
else
  echo -e "${YELLOW}▶ Stage 1: Build Check — SKIPPED (--skip-build)${NC}"
  echo ""
fi

# ---- Stage 2: Native unit tests ----
echo -e "${YELLOW}▶ Stage 2: Native Unit Tests${NC}"
pio test -e native_test || { echo -e "${RED}✗ Native tests FAILED${NC}"; exit 1; }
echo -e "${GREEN}✓ All native tests passed${NC}"
echo ""

# ---- Stage 3: Burn-in ----
echo -e "${YELLOW}▶ Stage 3: Burn-In (${BURN_IN_ITERS} iterations)${NC}"
for i in $(seq 1 "$BURN_IN_ITERS"); do
  echo "  🔥 Iteration $i/$BURN_IN_ITERS"
  # Check for any ERRORED or FAILED suite — "succeeded" count may be 0 when cached
  OUTPUT=$(pio test -e native_test 2>&1)
  if echo "$OUTPUT" | grep -qE "ERRORED|FAILED"; then
    echo -e "${RED}✗ Burn-in FAILED on iteration $i${NC}"
    echo "$OUTPUT" | tail -20
    exit 1
  fi
done
echo -e "${GREEN}✓ Burn-in passed ($BURN_IN_ITERS iterations)${NC}"
echo ""

echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo -e "${GREEN}  ✅ Local CI pipeline PASSED${NC}"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
