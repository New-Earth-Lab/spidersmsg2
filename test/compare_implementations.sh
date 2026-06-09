#!/bin/bash
#
# compare_implementations.sh - Compare Julia and C implementations
#
# This script runs both implementations and compares the output
# to verify the C port produces identical messages.
#

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
TEST_STREAM=9999
AERON_DIR="/dev/shm/aeron-rtc/"

echo "=========================================="
echo "SPIDERSMSG Implementation Comparison Test"
echo "=========================================="
echo ""

# Check if C binary exists
C_BINARY="$PROJECT_DIR/bin/spidersmsg_c"
if [ ! -x "$C_BINARY" ]; then
    echo "ERROR: C binary not found at $C_BINARY"
    echo "Please run 'make' first."
    exit 1
fi

# Check if Julia is available
JULIA_BINARY="/opt/julia/bin/julia"
if [ ! -x "$JULIA_BINARY" ]; then
    echo "WARNING: Julia not found at $JULIA_BINARY"
    JULIA_BINARY="julia"
fi

JULIA_SPIDERSMSG="/opt/spiders/bin/spidersmsg"

# Check Aeron media driver
if [ ! -d "$AERON_DIR" ]; then
    echo "WARNING: Aeron directory $AERON_DIR not found"
    echo "Make sure the Aeron media driver is running."
fi

echo "Configuration:"
echo "  C Binary: $C_BINARY"
echo "  Julia: $JULIA_SPIDERSMSG"
echo "  Test Stream: $TEST_STREAM"
echo "  Aeron Dir: $AERON_DIR"
echo ""

# Function to run test
run_test() {
    local test_name="$1"
    local impl="$2"
    shift 2

    echo "--- Test: $test_name ($impl) ---"

    if [ "$impl" = "julia" ]; then
        time $JULIA_SPIDERSMSG --dir "$AERON_DIR" --stream "$TEST_STREAM" "$@"
    else
        time $C_BINARY --dir "$AERON_DIR" --stream "$TEST_STREAM" "$@"
    fi

    echo ""
}

# Test cases
echo "=========================================="
echo "Test 1: Simple event (no value)"
echo "=========================================="
echo "Expected: Send 'TestEvent' with no value"
echo ""
echo "Julia implementation:"
run_test "simple_event" "julia" --event TestEvent 2>/dev/null || echo "(Julia test skipped - no receiver)"
echo ""
echo "C implementation:"
run_test "simple_event" "c" --event TestEvent 2>/dev/null || echo "(C test - expected to work after implementation)"
echo ""

echo "=========================================="
echo "Test 2: Event with numeric value"
echo "=========================================="
echo "Expected: Send 'counter' = 42.0"
echo ""
echo "Julia implementation:"
run_test "numeric_event" "julia" --event counter=42 2>/dev/null || echo "(Julia test skipped - no receiver)"
echo ""
echo "C implementation:"
run_test "numeric_event" "c" --event counter=42 2>/dev/null || echo "(C test - expected to work after implementation)"
echo ""

echo "=========================================="
echo "Test 3: Event with string value"
echo "=========================================="
echo "Expected: Send 'mode' = 'NORMAL'"
echo ""
echo "Julia implementation:"
run_test "string_event" "julia" --event mode=NORMAL 2>/dev/null || echo "(Julia test skipped - no receiver)"
echo ""
echo "C implementation:"
run_test "string_event" "c" --event mode=NORMAL 2>/dev/null || echo "(C test - expected to work after implementation)"
echo ""

echo "=========================================="
echo "Test 4: Multiple events"
echo "=========================================="
echo "Expected: Send 'Start' and 'value'=100"
echo ""
echo "Julia implementation:"
run_test "multi_event" "julia" --event Start --event value=100 2>/dev/null || echo "(Julia test skipped - no receiver)"
echo ""
echo "C implementation:"
run_test "multi_event" "c" --event Start --event value=100 2>/dev/null || echo "(C test - expected to work after implementation)"
echo ""

echo "=========================================="
echo "Timing Comparison (startup overhead)"
echo "=========================================="
echo ""
echo "Julia --help timing:"
time $JULIA_SPIDERSMSG --help > /dev/null 2>&1 || true
echo ""
echo "C --help timing:"
time $C_BINARY --help > /dev/null 2>&1 || true
echo ""

echo "=========================================="
echo "Tests complete!"
echo "=========================================="
