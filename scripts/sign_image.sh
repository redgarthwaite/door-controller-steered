#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
KEY="$PROJECT_DIR/keys/signing-key.pem"

INPUT="$1"
VERSION="$2"
OUTPUT="${3:-signed_$(basename "$INPUT")}"

if [ -z "$INPUT" ] || [ -z "$VERSION" ]; then
    echo "Usage: $0 <input_binary> <version> [output_path]"
    echo "Example: $0 build/app.bin 1.0.0 build/app-v1-signed.bin"
    exit 1
fi

if [ ! -f "$INPUT" ]; then
    echo "Error: Input file not found: $INPUT"
    exit 1
fi

if [ ! -f "$KEY" ]; then
    echo "Error: Signing key not found at $KEY"
    echo "Run scripts/setup_env.sh to generate it."
    exit 1
fi

imgtool sign \
    --key "$KEY" \
    --align 4 \
    --version "$VERSION" \
    --header-size 0x20 \
    --pad-header \
    --pad \
    --slot-size 0x1C0000 \
    "$INPUT" "$OUTPUT"

echo "Signed image written to: $OUTPUT"
