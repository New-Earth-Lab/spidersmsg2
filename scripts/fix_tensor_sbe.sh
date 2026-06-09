#!/bin/bash
# Fix TensorMessage.h to match Julia's schema interpretation
# The SBE Java tool doesn't handle length="3" on uint8 fields properly

FILE="$1"
if [ ! -f "$FILE" ]; then
    echo "Usage: $0 <TensorMessage.h>"
    exit 1
fi

# Fix block length: 106 -> 108
sed -i 's/SBE_BLOCK_LENGTH = static_cast<std::uint16_t>(106)/SBE_BLOCK_LENGTH = static_cast<std::uint16_t>(108)/g' "$FILE"
sed -i 's/return static_cast<std::uint16_t>(106)/return static_cast<std::uint16_t>(108)/g' "$FILE"

# Fix hash field offset: 102 -> 104 (because reserved1 is 3 bytes, not 1)
sed -i 's/m_offset + 102/m_offset + 104/g' "$FILE"

# Fix reserved1 encoding length: 1 -> 3
sed -i 's/reserved1EncodingLength() SBE_NOEXCEPT\n    {\n        return 1;/reserved1EncodingLength() SBE_NOEXCEPT\n    {\n        return 3;/g' "$FILE"

# Alternative single-line fix for encoding length
sed -i '/reserved1EncodingLength/,/return 1/{s/return 1;/return 3;/}' "$FILE"

# Fix offset() const method name conflict
sed -i 's/SBE_NODISCARD std::uint64_t offset() const/SBE_NODISCARD std::uint64_t bufferOffset() const/g' "$FILE"

echo "Fixed $FILE"
