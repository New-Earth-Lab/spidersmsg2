# spidersmsg C++ Port - Implementation Documentation

## Overview

This document describes the port of the Julia-based `spidersmsg` tool to C++. The tool sends SPIDERS event messages over Aeron IPC using Simple Binary Encoding (SBE).

### Benefits of C++ Rewrite
- **Fast startup time**: Julia has significant JIT compilation overhead (~2-5 seconds). C++ binary starts instantly.
- **Lower memory footprint**: No Julia runtime required
- **System integration**: Easier to integrate with other C/C++ services
- **Generated SBE codecs**: Message encoding/decoding is generated from the same XML schemas used by Julia, ensuring wire-format compatibility and eliminating manual encoding errors

## Current Julia Implementation Analysis

### Source Files
- **Main script**: `/opt/spiders/bin/spidersmsg` (bash wrapper)
- **Julia module**: `/home/spiders/.julia/dev/SpidersMessageEncoding/app/src/SpidersMessageSender.jl`
- **Encoding library**: `/home/spiders/.julia/dev/SpidersMessageEncoding/src/SpidersMessageEncoding.jl`
- **SBE schemas**: `/home/spiders/.julia/dev/SpidersMessageEncoding/sbe-schemas/`

### Command-Line Interface (Scope: Features Used in History)

```
spidersmsg --stream <N> [--dir <path>] [--event <name>[=<value>]]...
```

**Required Arguments:**
- `--stream <N>`: Aeron stream ID (integer)

**Optional Arguments:**
- `--dir <path>`: Aeron media driver directory (default: `/dev/shm/aeron-rtc/`)
- `--event <name>`: Send event with no value
- `--event <key>=<value>`: Send event with value (can be repeated)


### Usage Examples (from history.txt)

```bash
# Simple events (no value)
spidersmsg --stream 301 --event Stop
spidersmsg --stream 401 --event Play
spidersmsg --stream 901 --event Connect
spidersmsg --stream 801 --event StatusRequest

# Events with numeric values
spidersmsg --stream 901 --event serialno=27261006
spidersmsg --stream 1831 --event Ch6PCOunter=1
spidersmsg --stream 2111 --event outlet_7=0

# Events with string values
spidersmsg --stream 1831 --event Ch6Mode=NORMAL

# Events with FITS file values
spidersmsg --stream 701 --event dark=/mnt/datadrive/DATA/Goldeye/dark.fits

# Multiple events in one command
spidersmsg --stream 701 --event dark=/path/dark.fits --event flat=/path/flat.fits --event Play

# With explicit Aeron directory
spidersmsg --dir /dev/shm/aeron-rtc/ --stream 701 --event Stop

# sending arrays instead of events
spidersmsg --dir /dev/shm/aeron-rtc/ --array nd-array.fits --description=test
```

## SBE Code Generation

### Overview

Message encoding/decoding code is **generated** from the SBE XML schemas using the official SBE tool from Real Logic. This ensures wire-format compatibility with the Julia implementation and eliminates manual encoding errors.

### Why C++ (Not C)

The SBE tool supports multiple target languages. The **C++ generator is production-ready**, while the **C generator is work-in-progress**. C++ is the recommended choice for native code generation.

### SBE Schemas

The schemas are located at: `/home/spiders/.julia/dev/SpidersMessageEncoding/sbe-schemas/`

| File | Schema ID | Description |
|------|-----------|-------------|
| `common-types.xml` | - | Shared types (SpidersMessageHeader, varDataEncoding, etc.) |
| `event.xml` | 6 | EventMessage, StatusRequestMessage |
| `tensor.xml` | 1 | TensorMessage, SparseMatrixCSXMessage, SparseVectorMessage, DiagonalMatrixMessage |
| `log.xml` | 10 | LogMessage |
| `generic.xml` | 9 | GenericMessage (base of all messages) |
| `chunk.xml` | 3 | ChunkHeaderMessage, ChunkDataMessage |

### Installing SBE Tool

The SBE tool is a Java JAR file that generates C++ code from schemas:

```bash
# Download SBE tool (check for latest version at https://github.com/aeron-io/simple-binary-encoding/releases)
SBE_VERSION=1.33.1
curl -L -o /opt/sbe/sbe-all-${SBE_VERSION}.jar \
    https://github.com/aeron-io/simple-binary-encoding/releases/download/${SBE_VERSION}/sbe-all-${SBE_VERSION}.jar

# Requires Java 11+
sudo dnf install java-11-openjdk
```

### Code Generation Command

```bash
SBE_VERSION=1.33.1
SBE_SCHEMAS=/home/spiders/.julia/dev/SpidersMessageEncoding/sbe-schemas

# Generate C++ codecs for each schema
for schema in event.xml tensor.xml log.xml generic.xml chunk.xml; do
    java -Dsbe.generate.ir=true \
         -Dsbe.target.language=Cpp \
         -Dsbe.target.namespace=spiders::sbe \
         -Dsbe.output.dir=src/generated \
         -Dsbe.errorLog=yes \
         -jar /opt/sbe/sbe-all-${SBE_VERSION}.jar \
         ${SBE_SCHEMAS}/${schema}
done
```

### Generated Files

After running the SBE tool, the following C++ headers are generated in `src/generated/`:

```
src/generated/
├── spiders/
│   └── sbe/
│       ├── MessageHeader.h           # SBE message header
│       ├── SpidersMessageHeader.h    # Common SPIDERS header
│       ├── EventMessage.h            # Event message encoder/decoder
│       ├── ValueFormat.h             # ValueFormat enum
│       ├── TensorMessage.h           # Tensor message encoder/decoder
│       ├── Order.h                   # Order enum
│       ├── Scalar.h                  # Scalar data type enum
│       └── ...                       # Other message types
```

### Using Generated Codecs

The generated code uses a flyweight pattern for zero-copy encoding/decoding:

```cpp
#include "spiders/sbe/EventMessage.h"
#include "spiders/sbe/MessageHeader.h"

// Encoding example
char buffer[4096];
spiders::sbe::MessageHeader hdr;
spiders::sbe::EventMessage msg;

hdr.wrap(buffer, 0, 0, sizeof(buffer))
   .blockLength(EventMessage::sbeBlockLength())
   .templateId(EventMessage::sbeTemplateId())
   .schemaId(EventMessage::sbeSchemaId())
   .version(EventMessage::sbeSchemaVersion());

msg.wrapForEncode(buffer, hdr.encodedLength(), sizeof(buffer));
msg.header()
   .timestampNs(current_time_ns())
   .correlationId(generate_correlation_id());
msg.putName("TestEvent");
msg.format(spiders::sbe::ValueFormat::ValueFormatNumber);
// ... set value data
```

## SBE Message Structures (Reference)

The following structures document the wire format. The actual encoding/decoding is handled by the generated C++ classes above.

### Common Header (SpidersMessageHeader) - 72 bytes

All SPIDERS messages start with this header:

| Offset | Type | Field | Description |
|--------|------|-------|-------------|
| 0 | int64 | channelRcvTimestampNs | Receive timestamp (ns) |
| 8 | int64 | channelSndTimestampNs | Send timestamp (ns) |
| 16 | int64 | timestampNs | Message timestamp (ns) |
| 24 | int64 | correlationId | Unique tracking number |
| 32 | char[32] | description | Metadata field |

### SBE Message Header - 8 bytes

Standard SBE framing header (prepended to message):

| Offset | Type | Field | Description |
|--------|------|-------|-------------|
| 0 | uint16 | blockLength | Length of fixed fields |
| 2 | uint16 | templateId | Message type ID |
| 4 | uint16 | schemaId | Schema ID |
| 6 | uint16 | version | Schema version |

### EventMessage Structure

Schema ID: 6, Template ID: 1

**Fixed Fields (116 bytes):**
- SBE Header (8 bytes)
- SpidersMessageHeader (72 bytes)
- name: char[32] - Event name
- format: int32 - ValueFormat enum (0=Nothing, 1=Number, 2=String, 3=Message)

**Variable Fields:**
- value: varDataEncoding (uint32 length + bytes)

### TensorMessage Structure

Schema ID: 1, Template ID: 1

**Fixed Fields (124 bytes):**
- SBE Header (8 bytes)
- SpidersMessageHeader (72 bytes)
- format: uint32 - GenICam pixel format
- shape: uint32[4] - Dimensions
- offset: uint32[4] - Subarray offsets
- order: uint8 - Row/column major (0=Row, 1=Column)
- reserved: uint8[3] - Padding
- hash: uint32 - CRC32 of header fields

**Variable Fields:**
- values: varDataEncoding (uint32 length + bytes)

## Communication Flow

### Send Events Flow

1. Parse command-line arguments
2. Initialize Aeron context with specified directory
3. Create publisher on specified stream with URI `aeron:ipc`
4. Create subscriber on stream+1 (status channel) for acknowledgments
5. For each `--event`:
   - Create EventMessage with:
     - correlationId = random int64
     - timestampNs = current time in nanoseconds
     - name = event name
     - format = determined by value type
     - value = encoded value (if present)
6. Concatenate all EventMessages into single buffer
7. Publish buffer via Aeron
8. Poll status channel for ACK responses (2.5s timeout)
9. Print ACK confirmations
10. Clean up and exit

### Value Type Detection

```
if value is None/empty:
    format = VALUE_FORMAT_NOTHING
    value_data = empty

elif value ends with ".fits" or ".fit":
    Load FITS file primary HDU
    Create TensorMessage with array data
    format = VALUE_FORMAT_MESSAGE
    value_data = TensorMessage bytes

elif value parses as float:
    format = VALUE_FORMAT_NUMBER
    value_data = float64 little-endian (8 bytes)

else:
    format = VALUE_FORMAT_STRING
    value_data = UTF-8 string bytes
```

## Dependencies for C++ Implementation

### Required Libraries

1. **Aeron C Client** (installed at `/opt/aeron/`)
   - Headers: `/opt/aeron/include/aeron/aeronc.h`
   - Library: `/opt/aeron/lib/libaeron.so`

2. **CFITSIO** (needs installation)
   ```bash
   sudo dnf install cfitsio cfitsio-devel
   ```

3. **SBE Tool** (for code generation - build-time dependency)
   ```bash
   # Download SBE tool
   SBE_VERSION=1.33.1
   sudo mkdir -p /opt/sbe
   sudo curl -L -o /opt/sbe/sbe-all-${SBE_VERSION}.jar \
       https://github.com/aeron-io/simple-binary-encoding/releases/download/${SBE_VERSION}/sbe-all-${SBE_VERSION}.jar

   # Requires Java 11+ runtime
   sudo dnf install java-11-openjdk-headless
   ```

4. **C++17 Compiler**
   - GCC 7+ or Clang 5+ with C++17 support
   - The generated SBE code requires C++17 features

### Compiler Flags

```makefile
CXX = g++
CXXFLAGS = -std=c++17 -I/opt/aeron/include -Isrc/generated -Wall -Wextra -O2
LDFLAGS = -L/opt/aeron/lib -laeron -lcfitsio
```

## Aeron C API Usage

### Key Functions

```c
// Context management
int aeron_context_init(aeron_context_t **context);
int aeron_context_set_dir(aeron_context_t *context, const char *value);
int aeron_context_close(aeron_context_t *context);

// Client management
int aeron_init(aeron_t **client, aeron_context_t *context);
int aeron_start(aeron_t *client);
int aeron_close(aeron_t *client);

// Publication (async)
int aeron_async_add_publication(
    aeron_async_add_publication_t **async,
    aeron_t *client,
    const char *uri,      // "aeron:ipc"
    int32_t stream_id);
int aeron_async_add_publication_poll(
    aeron_publication_t **publication,
    aeron_async_add_publication_t *async);

// Subscription (async)
int aeron_async_add_subscription(
    aeron_async_add_subscription_t **async,
    aeron_t *client,
    const char *uri,
    int32_t stream_id,
    aeron_on_available_image_t on_available_image_handler,
    void *on_available_image_clientd,
    aeron_on_unavailable_image_t on_unavailable_image_handler,
    void *on_unavailable_image_clientd);
int aeron_async_add_subscription_poll(
    aeron_subscription_t **subscription,
    aeron_async_add_subscription_t *async);

// Publishing
int64_t aeron_publication_offer(
    aeron_publication_t *publication,
    const uint8_t *buffer,
    size_t length,
    NULL,  // reserved_value_supplier
    NULL); // clientd

// Polling
int aeron_subscription_poll(
    aeron_subscription_t *subscription,
    aeron_fragment_handler_t handler,
    void *clientd,
    size_t fragment_limit);
```

## Testing Strategy

### Test Cases

1. **Basic event (no value)**
   ```bash
   ./bin/spidersmsg --stream 9999 --event TestEvent
   ```

2. **Event with numeric value**
   ```bash
   ./bin/spidersmsg --stream 9999 --event counter=42
   ```

3. **Event with string value**
   ```bash
   ./bin/spidersmsg --stream 9999 --event mode=TEST
   ```

4. **Event with FITS file**
   ```bash
   ./bin/spidersmsg --stream 9999 --event data=/path/to/test.fits
   ```

5. **Multiple events**
   ```bash
   ./bin/spidersmsg --stream 9999 --event Start --event value=100
   ```

6. **Array messages**
    ```bash
    ./bin/spidersmsg --stream 9999 --array /path/to/test.fits
    ```

### Verification

Use the Julia version to receive messages and verify encoding is compatible:

```julia
using Aeron, SpidersMessageEncoding

ctx = AeronContext(; dir="/dev/shm/aeron-rtc/")
conf = AeronConfig(; uri="aeron:ipc", stream=9999)

Aeron.subscriber(ctx, conf) do sub
    for frame in sub
        msg = SpidersMessageEncoding.sbedecode(frame.buffer)
        println(msg)
    end
end
```

## File Structure for C++ Implementation

```
spidersmsg2/
├── README.md             # Project overview
├── IMPLEMENTATION.md     # This document
├── Makefile
├── src/
│   ├── main.cpp          # Entry point, argument parsing
│   ├── aeron_client.cpp  # Aeron connection management
│   ├── aeron_client.hpp
│   ├── message_sender.cpp # Message encoding using generated SBE codecs
│   ├── message_sender.hpp
│   ├── fits_reader.cpp   # FITS file reading
│   ├── fits_reader.hpp
│   ├── spidersmsg.hpp    # Common definitions
│   └── generated/        # SBE-generated code (do not edit manually)
│       └── spiders/
│           └── sbe/
│               ├── MessageHeader.h
│               ├── SpidersMessageHeader.h
│               ├── EventMessage.h
│               ├── ValueFormat.h
│               ├── TensorMessage.h
│               ├── Order.h
│               ├── Scalar.h
│               └── ...
├── test/
│   ├── test_sbe.cpp      # Unit tests for SBE encoding
│   ├── test_fits.cpp     # Unit tests for FITS reading
│   ├── test_receiver.jl  # Julia receiver for interop testing
│   ├── create_test_fits.jl
│   ├── compare_implementations.sh
│   └── test.fits         # Sample FITS file
└── bin/
    └── spidersmsg        # Compiled binary
```

### Build Process

The Makefile includes a target to generate SBE code before compilation:

```makefile
SBE_VERSION = 1.33.1
SBE_JAR = /opt/sbe/sbe-all-$(SBE_VERSION).jar
SBE_SCHEMAS = /home/spiders/.julia/dev/SpidersMessageEncoding/sbe-schemas
GENERATED_DIR = src/generated

# Generate SBE C++ codecs
.PHONY: generate-sbe
generate-sbe:
	@mkdir -p $(GENERATED_DIR)
	@for schema in event.xml tensor.xml log.xml generic.xml chunk.xml; do \
		java -Dsbe.generate.ir=true \
		     -Dsbe.target.language=Cpp \
		     -Dsbe.target.namespace=spiders::sbe \
		     -Dsbe.output.dir=$(GENERATED_DIR) \
		     -Dsbe.errorLog=yes \
		     -jar $(SBE_JAR) \
		     $(SBE_SCHEMAS)/$$schema; \
	done

# Main build depends on generated code
all: generate-sbe bin/spidersmsg
```
