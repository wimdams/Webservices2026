const BASE: usize = 0x4002_B000;

const CR: *mut u32 = (BASE + 0x00) as *mut u32;
const ISR: *const u32 = (BASE + 0x04) as *const u32;
const IFCR: *mut u32 = (BASE + 0x08) as *mut u32;

const OPFCCR: *mut u32 = (BASE + 0x34) as *mut u32;
const OCOLR: *mut u32 = (BASE + 0x38) as *mut u32;
const OMAR: *mut u32 = (BASE + 0x3C) as *mut u32;
const OOR: *mut u32 = (BASE + 0x40) as *mut u32;
const NLR: *mut u32 = (BASE + 0x44) as *mut u32;

const MODE_R2M: u32 = 0b11 << 16;
const FORMAT_RGB565: u32 = 0b010;

const START: u32 = 1;
const TRANSFER_COMPLETE: u32 = 1 << 1;
const ERRORS: u32 = (1 << 0) | (1 << 5);

const FGMAR: *mut u32 = (BASE + 0x0C) as *mut u32;
const FGOR: *mut u32 = (BASE + 0x10) as *mut u32;
const FGPFCCR: *mut u32 = (BASE + 0x1C) as *mut u32;

const MODE_M2M: u32 = 0b00 << 16;
const MODE_M2M_PFC: u32 = 0b01 << 16;

const FGCLUT: *mut u32 = (BASE + 0x400) as *mut u32;

const FORMAT_L8: u32 = 0b0101;

const CLUT_SIZE_SHIFT: u32 = 8;
const CLUT_START: u32 = 1 << 5;
const CLUT_ACCESS_ERROR: u32 = 1 << 3;

#[inline]
pub const fn rgb565_to_argb8888(color: u16) -> u32 {
    let r = ((color >> 11) & 0x1F) as u32;
    let g = ((color >> 5) & 0x3F) as u32;
    let b = (color & 0x1F) as u32;

    let r = (r << 3) | (r >> 2);
    let g = (g << 2) | (g >> 4);
    let b = (b << 3) | (b >> 2);

    0xFF00_0000 | (r << 16) | (g << 8) | b
}

/// # Safety
/// The destination must be valid for the entire transfer.
/// DMA2D must not be used concurrently elsewhere.
pub unsafe fn fill(
    address: *mut u16,
    stride: usize,
    width: usize,
    height: usize,
    color: u16,
) -> bool {
    if width == 0 || height == 0 {
        return true;
    }

    if width > stride || width > 0x3FFF || height > 0xFFFF || stride - width > 0x3FFF {
        return false;
    }

    unsafe {
        while CR.read_volatile() & START != 0 {
            core::hint::spin_loop();
        }

        IFCR.write_volatile(0x3F);

        CR.write_volatile(MODE_R2M);
        OPFCCR.write_volatile(FORMAT_RGB565);
        OCOLR.write_volatile(color as u32);

        OMAR.write_volatile(address as u32);
        OOR.write_volatile((stride - width) as u32);

        NLR.write_volatile(((width as u32) << 16) | height as u32);

        cortex_m::asm::dsb();

        CR.write_volatile(MODE_R2M | START);

        loop {
            let status = ISR.read_volatile();

            if status & ERRORS != 0 {
                return false;
            }

            if status & TRANSFER_COMPLETE != 0 {
                break;
            }

            core::hint::spin_loop();
        }

        IFCR.write_volatile(0x3F);
        cortex_m::asm::dsb();
    }

    true
}

/// # Safety
/// Both pointers must reference valid DMA-accessible memory.
/// Source and destination must not overlap.
/// DMA2D must be exclusively owned by this driver.
pub unsafe fn copy_rgb565(
    src: *const u16,
    dst: *mut u16,
    src_stride: usize,
    dst_stride: usize,
    width: usize,
    height: usize,
) -> bool {
    if width == 0 || height == 0 {
        return true;
    }

    if width > src_stride
        || width > dst_stride
        || width > 0x3FFF
        || height > 0xFFFF
        || src_stride - width > 0x3FFF
        || dst_stride - width > 0x3FFF
    {
        return false;
    }

    if (src as usize | dst as usize) & 1 != 0 {
        return false;
    }

    unsafe {
        while CR.read_volatile() & START != 0 {
            core::hint::spin_loop();
        }

        IFCR.write_volatile(0x3F);

        CR.write_volatile(MODE_M2M);

        FGMAR.write_volatile(src as u32);
        FGOR.write_volatile((src_stride - width) as u32);
        FGPFCCR.write_volatile(FORMAT_RGB565);

        OMAR.write_volatile(dst as u32);
        OOR.write_volatile((dst_stride - width) as u32);
        OPFCCR.write_volatile(FORMAT_RGB565);

        NLR.write_volatile(((width as u32) << 16) | height as u32);

        cortex_m::asm::dsb();

        CR.write_volatile(MODE_M2M | START);

        loop {
            let status = ISR.read_volatile();

            if status & ERRORS != 0 {
                CR.write_volatile(CR.read_volatile() | (1 << 2));

                while CR.read_volatile() & START != 0 {
                    core::hint::spin_loop();
                }

                IFCR.write_volatile(0x3F);
                return false;
            }

            if status & TRANSFER_COMPLETE != 0 {
                break;
            }
        }

        IFCR.write_volatile(0x3F);
        cortex_m::asm::dsb();
    }

    true
}

/// # Safety
/// DMA2D must be exclusively owned by this driver.
pub unsafe fn load_clut(len: usize, mut get_color: impl FnMut(usize) -> u16) -> bool {
    if len == 0 || len > 256 {
        return false;
    }

    unsafe {
        while CR.read_volatile() & START != 0 || FGPFCCR.read_volatile() & CLUT_START != 0 {
            core::hint::spin_loop();
        }

        IFCR.write_volatile(0x3F);

        let config = FORMAT_L8 | (((len - 1) as u32) << CLUT_SIZE_SHIFT);

        FGPFCCR.write_volatile(config);

        for i in 0..len {
            let color = rgb565_to_argb8888(get_color(i));

            FGCLUT.add(i).write_volatile(color);
        }

        cortex_m::asm::dsb();

        let success = ISR.read_volatile() & CLUT_ACCESS_ERROR == 0;

        IFCR.write_volatile(0x3F);

        success
    }
}

/// # Safety
/// Source and destination must be valid DMA-accessible memory regions and must not overlap.
/// The correct CLUT must already be loaded.
/// DMA2D must be exclusively owned by this driver.
pub unsafe fn copy_lut8(
    src: *const u8,
    dst: *mut u16,
    dst_stride: usize,
    width: usize,
    height: usize,
    lut_len: usize,
) -> bool {
    if width == 0 || height == 0 {
        return true;
    }

    if src.is_null()
        || dst.is_null()
        || width > dst_stride
        || width > 0x3FFF
        || height > 0xFFFF
        || dst_stride - width > 0x3FFF
        || lut_len == 0
        || lut_len > 256
    {
        return false;
    }

    unsafe {
        while CR.read_volatile() & START != 0 || FGPFCCR.read_volatile() & CLUT_START != 0 {
            core::hint::spin_loop();
        }

        IFCR.write_volatile(0x3F);

        CR.write_volatile(MODE_M2M_PFC);

        FGMAR.write_volatile(src as u32);
        FGOR.write_volatile(0);

        FGPFCCR.write_volatile(FORMAT_L8 | (((lut_len - 1) as u32) << CLUT_SIZE_SHIFT));

        OMAR.write_volatile(dst as u32);
        OOR.write_volatile((dst_stride - width) as u32);

        OPFCCR.write_volatile(FORMAT_RGB565);

        NLR.write_volatile(((width as u32) << 16) | height as u32);

        cortex_m::asm::dsb();

        CR.write_volatile(MODE_M2M_PFC | START);

        loop {
            let status = ISR.read_volatile();

            if status & (ERRORS | CLUT_ACCESS_ERROR) != 0 {
                CR.write_volatile(CR.read_volatile() | (1 << 2));

                while CR.read_volatile() & START != 0 {
                    core::hint::spin_loop();
                }

                IFCR.write_volatile(0x3F);
                cortex_m::asm::dsb();

                return false;
            }

            if status & TRANSFER_COMPLETE != 0 {
                break;
            }

            core::hint::spin_loop();
        }

        IFCR.write_volatile(0x3F);
        cortex_m::asm::dsb();
    }

    true
}
