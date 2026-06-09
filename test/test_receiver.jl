#!/usr/bin/env julia
#
# test_receiver.jl - Julia receiver for testing C implementation
#
# Usage: julia test_receiver.jl [stream_id]
#
# This script subscribes to the specified Aeron stream and prints
# any received SPIDERS messages. Use it to verify the C implementation
# produces correctly-encoded messages.

using Aeron
using SpidersMessageEncoding

function main()
    stream_id = length(ARGS) >= 1 ? parse(Int, ARGS[1]) : 9999
    aeron_dir = "/dev/shm/aeron-rtc/"

    println("Test Receiver")
    println("=============")
    println("Aeron dir: $aeron_dir")
    println("Listening on stream: $stream_id")
    println("Press Ctrl+C to exit")
    println()

    ctx = AeronContext(; dir=aeron_dir)
    conf = AeronConfig(; uri="aeron:ipc", stream=stream_id)

    Aeron.subscriber(ctx, conf) do sub
        println("Subscribed. Waiting for messages...")

        for frame in sub
            println("\n--- Received message ($(length(frame.buffer)) bytes) ---")

            try
                # Try to decode as SPIDERS message
                msg = SpidersMessageEncoding.sbedecode(frame.buffer)

                println("Message type: $(typeof(msg))")
                println("Correlation ID: $(msg.header.correlationId)")
                println("Timestamp: $(msg.header.TimestampNs)")
                println("Description: '$(String(msg.header.description))'")

                if msg isa EventMessage
                    println("Event name: '$(String(msg.name))'")
                    println("Format: $(msg.format)")

                    arg = getargument(msg)
                    if isnothing(arg)
                        println("Value: (none)")
                    elseif arg isa Float64
                        println("Value (number): $arg")
                    elseif arg isa String
                        println("Value (string): '$arg'")
                    elseif arg isa SimpleBinaryEncoding.AbstractMessage
                        println("Value (message): $(typeof(arg))")
                        if arg isa TensorMessage
                            println("  Shape: $(size(arg))")
                            println("  Format: $(arg.format)")
                            data = arraydata(arg)
                            println("  Data preview: $(data[1:min(5, length(data))])")
                        end
                    else
                        println("Value: $arg")
                    end
                elseif msg isa TensorMessage
                    println("Shape: $(size(msg))")
                    println("Format: $(msg.format)")
                    data = arraydata(msg)
                    println("Data size: $(length(data)) elements")
                    println("Data preview: $(data[1:min(5, length(data))])")
                end

            catch e
                println("Error decoding message: $e")
                println("Raw bytes (first 64): $(frame.buffer[1:min(64, length(frame.buffer))])")
            end

            println("--- End message ---")
        end
    end
end

main()
