#!/usr/bin/env julia
#
# create_test_fits.jl - Create test FITS files for testing
#

using FITSIO

function main()
    test_dir = dirname(@__FILE__)

    # Create a simple 10x10 Float32 array
    println("Creating test FITS files...")

    # 2D Float32 array
    data_2d = Float32[i + j*0.1 for i in 1:10, j in 1:10]
    FITS(joinpath(test_dir, "test_2d_float32.fits"), "w") do f
        write(f, data_2d)
    end
    println("Created: test_2d_float32.fits (10x10 Float32)")

    # 1D Int16 array (stored as 2D with trailing 1)
    data_1d = Int16.(1:100)
    data_1d_2d = reshape(data_1d, 100, 1)
    FITS(joinpath(test_dir, "test_1d_int16.fits"), "w") do f
        write(f, data_1d_2d)
    end
    println("Created: test_1d_int16.fits (100 Int16)")

    # 2D UInt16 array (common for images)
    data_img = UInt16[i * j for i in 1:64, j in 1:64]
    FITS(joinpath(test_dir, "test_image_uint16.fits"), "w") do f
        write(f, data_img)
    end
    println("Created: test_image_uint16.fits (64x64 UInt16)")

    println("\nDone. Test files created in: $test_dir")
end

main()
