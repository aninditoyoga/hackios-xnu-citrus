

            '--tags_offset', '0x01e00000', '--pagesize', '4096']
elif hdr == 2:
    # the layout the Poco M3's bootloader took in the image that worked:
    # header version 2, a 16 MB header area, the kernel at 0x1000000 in the file
    # and loaded at 0x8000.
    kernel_file_offset = 0x01000000
    kernel_len = os.path.getsize(kernel)
    ramdisk_offset = kernel_file_offset + ((kernel_len + 4095) // 4096) * 4096
    cmd += ['--header_version', '2', '--base', hex(kernel_file_offset), '--kernel_offset', hex(kernel_file_offset),
            '--ramdisk_offset', hex(ramdisk_offset), '--second_offset', '0x00000000',
            '--tags_offset', '0x00000100', '--pagesize', '4096', '--os_version', '0x20000199']
else:
    cmd += ['--header_version', '1']
try:
    subprocess.check_call(cmd)
finally:
    os.unlink(kernel)
print(f'{args.output}: {os.path.getsize(args.output)} bytes (shim {len(shim)}, uncompressed {len(blob)})')
