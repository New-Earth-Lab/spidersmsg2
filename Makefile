# Makefile for spidersmsg C++ implementation with SBE code generation

CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2 -g
CXXFLAGS += -I/opt/aeron/include
CXXFLAGS += -I/usr/include/cfitsio
CXXFLAGS += -I$(SRC_DIR)
CXXFLAGS += -I$(GENERATED_DIR)

LDFLAGS = -L/opt/aeron/lib
LDFLAGS += -Wl,-rpath,/opt/aeron/lib
LIBS = -laeron -lcfitsio -lm -lpthread

SRC_DIR = src
BIN_DIR = bin
TEST_DIR = test
GENERATED_DIR = src/generated

# SBE code generation settings
SBE_VERSION = 1.33.1
SBE_JAR = /opt/sbe/sbe-all-$(SBE_VERSION).jar
SBE_SCHEMAS = /home/spiders/.julia/dev/SpidersMessageEncoding/sbe-schemas

# Source files
SRCS = $(SRC_DIR)/main.cpp \
       $(SRC_DIR)/message_sender.cpp \
       $(SRC_DIR)/aeron_client.cpp \
       $(SRC_DIR)/fits_reader.cpp

# Object files
OBJS = $(SRCS:.cpp=.o)

# Binary target
TARGET = $(BIN_DIR)/spidersmsg

# Standalone read-only status poller (independent of the spidersmsg send path)
POLL_TARGET = $(BIN_DIR)/spiderspoll
POLL_SRC = $(SRC_DIR)/spiderspoll.cpp

# SBE generated marker file
SBE_MARKER = $(GENERATED_DIR)/.generated

# Default target
all: $(TARGET) $(POLL_TARGET)

# Create directories
$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(GENERATED_DIR):
	mkdir -p $(GENERATED_DIR)

# Generate SBE C++ codecs
.PHONY: generate-sbe
generate-sbe: $(SBE_MARKER)

$(SBE_MARKER): $(SBE_SCHEMAS)/event.xml $(SBE_SCHEMAS)/tensor.xml $(SBE_SCHEMAS)/common-types.xml | $(GENERATED_DIR)
	@echo "Generating SBE C++ codecs..."
	@echo "Pre-processing schemas to resolve XIncludes..."
	@for schema in event.xml tensor.xml; do \
		xmllint --xinclude $(SBE_SCHEMAS)/$$schema > $(GENERATED_DIR)/$${schema%.xml}-resolved.xml; \
		java -Dsbe.generate.ir=true \
		     -Dsbe.target.language=Cpp \
		     -Dsbe.target.namespace=spiders.sbe \
		     -Dsbe.output.dir=$(GENERATED_DIR) \
		     -Dsbe.errorLog=yes \
		     -jar $(SBE_JAR) \
		     $(GENERATED_DIR)/$${schema%.xml}-resolved.xml; \
	done
	@echo "Post-processing generated code to fix schema mismatches..."
	@if [ -f $(GENERATED_DIR)/spiders_sbe/TensorMessage.h ]; then \
		sed -i 's/SBE_NODISCARD std::uint64_t offset() const/SBE_NODISCARD std::uint64_t bufferOffset() const/g' \
			$(GENERATED_DIR)/spiders_sbe/TensorMessage.h; \
		sed -i 's/SBE_BLOCK_LENGTH = static_cast<std::uint16_t>(106)/SBE_BLOCK_LENGTH = static_cast<std::uint16_t>(108)/g' \
			$(GENERATED_DIR)/spiders_sbe/TensorMessage.h; \
		sed -i 's/return static_cast<std::uint16_t>(106)/return static_cast<std::uint16_t>(108)/g' \
			$(GENERATED_DIR)/spiders_sbe/TensorMessage.h; \
		sed -i 's/m_offset + 102/m_offset + 104/g' \
			$(GENERATED_DIR)/spiders_sbe/TensorMessage.h; \
		sed -i '/reserved1EncodingLength/,/return 1/{s/return 1;/return 3;/}' \
			$(GENERATED_DIR)/spiders_sbe/TensorMessage.h; \
	fi
	@touch $(SBE_MARKER)
	@echo "SBE code generation complete."

# Link
$(TARGET): $(SBE_MARKER) $(OBJS) | $(BIN_DIR)
	$(CXX) $(LDFLAGS) -o $@ $(OBJS) $(LIBS)

# Build the standalone poller (only needs aeron + the generated SBE decoders)
$(POLL_TARGET): $(SBE_MARKER) $(POLL_SRC) | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $(POLL_SRC) -laeron -lpthread

# Compile
$(SRC_DIR)/%.o: $(SRC_DIR)/%.cpp $(SBE_MARKER)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# Clean
clean:
	rm -f $(SRC_DIR)/*.o
	rm -f $(TARGET) $(POLL_TARGET)

# Clean including generated code
distclean: clean
	rm -rf $(GENERATED_DIR)

# Install (copy to /opt/spiders/bin)
install: $(TARGET) $(POLL_TARGET)
	cp $(TARGET) /opt/spiders/bin/spidersmsg2
	chmod +x /opt/spiders/bin/spidersmsg2
	cp $(POLL_TARGET) /opt/spiders/bin/spiderspoll
	chmod +x /opt/spiders/bin/spiderspoll

# Test target
test: $(TARGET)
	@echo "Running basic tests..."
	@$(TARGET) --help && echo "Help test: PASS" || echo "Help test: FAIL"
	@echo "Tests complete."

# Debug build
debug: CXXFLAGS += -DDEBUG -O0
debug: clean $(TARGET)

# Header dependencies
$(SRC_DIR)/main.o: $(SRC_DIR)/spidersmsg.hpp $(SRC_DIR)/message_sender.hpp \
                   $(SRC_DIR)/aeron_client.hpp $(SRC_DIR)/fits_reader.hpp
$(SRC_DIR)/message_sender.o: $(SRC_DIR)/message_sender.hpp $(SRC_DIR)/spidersmsg.hpp
$(SRC_DIR)/aeron_client.o: $(SRC_DIR)/aeron_client.hpp
$(SRC_DIR)/fits_reader.o: $(SRC_DIR)/fits_reader.hpp

.PHONY: all clean distclean install test debug generate-sbe
