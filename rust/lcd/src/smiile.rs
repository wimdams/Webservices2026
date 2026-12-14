use crate::{dma2d, framebuffer::Framebuffer};

const HEADER_SIZE: usize = 20;

#[derive(Clone, Copy, Debug)]
pub enum Encoding {
    Rgb565,
    Lut8,
    Lut16,
}

impl Encoding {
    fn bytes_per_pixel(self) -> usize {
        match self {
            Self::Rgb565 | Self::Lut16 => 2,
            Self::Lut8 => 1,
        }
    }
}

#[derive(Debug)]
pub enum SmiileError {
    InvalidHeader,
    InvalidEncoding,
    InvalidDimensions,
    InvalidLut,
    InvalidFrameCount,
    InvalidSize,
    InvalidIndex,
}

impl SmiileError {
    pub fn message(&self) -> &'static core::ffi::CStr {
        match self {
            Self::InvalidHeader => c"SMIILE: Invalid header",

            Self::InvalidEncoding => c"SMIILE: Invalid encoding",

            Self::InvalidDimensions => c"SMIILE: Invalid dimensions",

            Self::InvalidLut => c"SMIILE: Invalid LUT",

            Self::InvalidFrameCount => c"SMIILE: Invalid frame count",

            Self::InvalidSize => c"SMIILE: Invalid file size",

            Self::InvalidIndex => c"SMIILE: Invalid LUT index",
        }
    }
}

#[derive(Clone, Copy)]
pub struct SmiileInfo {
    pub width: usize,
    pub height: usize,
    pub frame_count: usize,
    pub encoding: Encoding,

    lut_len: usize,
    frames_offset: usize,
    pixel_bytes: usize,
    frame_size: usize,

    pub duration_ms: u64,
}

pub struct Smiile<'a> {
    data: &'a [u8],
    pub info: SmiileInfo,
}

fn read_u32(data: &[u8], offset: usize) -> Option<u32> {
    let bytes: [u8; 4] = data.get(offset..offset.checked_add(4)?)?.try_into().ok()?;
    Some(u32::from_le_bytes(bytes))
}

fn read_u16(data: &[u8], offset: usize) -> Option<u16> {
    let bytes: [u8; 2] = data.get(offset..offset.checked_add(2)?)?.try_into().ok()?;
    Some(u16::from_le_bytes(bytes))
}

impl<'a> Smiile<'a> {
    pub fn parse(data: &'a [u8]) -> Result<Self, SmiileError> {
        if data.len() < HEADER_SIZE {
            return Err(SmiileError::InvalidHeader);
        }

        let flags = data[5];

        if data.get(0..4) != Some(b"smii") || data[4] != 0 || flags & 0b1111_1100 != 0 {
            return Err(SmiileError::InvalidHeader);
        }

        let encoding = match flags & 0b11 {
            0 => Encoding::Rgb565,
            1 => Encoding::Lut8,
            2 => Encoding::Lut16,
            _ => return Err(SmiileError::InvalidEncoding),
        };

        let lut_len = read_u16(data, 6).ok_or(SmiileError::InvalidHeader)? as usize;

        let height = read_u32(data, 12).ok_or(SmiileError::InvalidHeader)? as usize;

        let width = read_u32(data, 8).ok_or(SmiileError::InvalidHeader)? as usize;

        let frame_count = read_u32(data, 16).ok_or(SmiileError::InvalidHeader)? as usize;

        if width == 0 || height == 0 {
            return Err(SmiileError::InvalidDimensions);
        }

        if frame_count == 0 {
            return Err(SmiileError::InvalidFrameCount);
        }

        match encoding {
            Encoding::Rgb565 if lut_len != 0 => {
                return Err(SmiileError::InvalidLut);
            }

            Encoding::Lut8 if lut_len == 0 || lut_len > 256 => {
                return Err(SmiileError::InvalidLut);
            }

            Encoding::Lut16 if lut_len == 0 => {
                return Err(SmiileError::InvalidLut);
            }

            _ => {}
        }

        let pixel_count = width.checked_mul(height).ok_or(SmiileError::InvalidSize)?;

        let pixel_bytes = pixel_count
            .checked_mul(encoding.bytes_per_pixel())
            .ok_or(SmiileError::InvalidSize)?;

        let frame_size = pixel_bytes.checked_add(2).ok_or(SmiileError::InvalidSize)?;

        let lut_bytes = lut_len.checked_mul(2).ok_or(SmiileError::InvalidSize)?;

        let frames_offset = HEADER_SIZE
            .checked_add(lut_bytes)
            .ok_or(SmiileError::InvalidSize)?;

        let frames_size = frame_count
            .checked_mul(frame_size)
            .ok_or(SmiileError::InvalidSize)?;

        let expected_size = frames_offset
            .checked_add(frames_size)
            .ok_or(SmiileError::InvalidSize)?;

        if data.len() != expected_size {
            return Err(SmiileError::InvalidSize);
        }

        let mut smiile = Self {
            data,
            info: SmiileInfo {
                width,
                height,
                frame_count,
                encoding,
                lut_len,
                frames_offset,
                pixel_bytes,
                frame_size,
                duration_ms: 0,
            },
        };

        smiile.validate_indices()?;

        let mut duration = 0u64;

        for frame in 0..frame_count {
            duration += smiile.frame_delay(frame).ok_or(SmiileError::InvalidSize)? as u64;
        }

        smiile.info.duration_ms = duration;

        Ok(smiile)
    }

    fn frame_offset(&self, frame: usize) -> Option<usize> {
        if frame >= self.info.frame_count {
            return None;
        }

        Some(self.info.frames_offset + frame * self.info.frame_size)
    }

    pub fn frame_data(&self, frame: usize) -> Option<&'a [u8]> {
        let offset = self.frame_offset(frame)?;

        self.data.get(offset..offset + self.info.pixel_bytes)
    }

    pub fn frame_delay(&self, frame: usize) -> Option<u32> {
        let offset = self.frame_offset(frame)? + self.info.pixel_bytes;

        Some(read_u16(self.data, offset)?.max(1) as u32)
    }

    fn lut_color(&self, index: usize) -> Option<u16> {
        if index >= self.info.lut_len {
            return None;
        }

        read_u16(self.data, HEADER_SIZE + index * 2)
    }

    /// # Safety
    /// The metadata must belong to this exact,
    /// previously validated and unchanged file.
    pub(crate) unsafe fn from_validated(data: &'a [u8], info: SmiileInfo) -> Self {
        Self { data, info }
    }

    fn validate_indices(&self) -> Result<(), SmiileError> {
        for frame in 0..self.info.frame_count {
            let pixels = self.frame_data(frame).ok_or(SmiileError::InvalidSize)?;

            match self.info.encoding {
                Encoding::Rgb565 => {}

                Encoding::Lut8 => {
                    for &index in pixels {
                        if index as usize >= self.info.lut_len {
                            return Err(SmiileError::InvalidIndex);
                        }
                    }
                }

                Encoding::Lut16 => {
                    for bytes in pixels.chunks_exact(2) {
                        let index = u16::from_le_bytes([bytes[0], bytes[1]]) as usize;

                        if index >= self.info.lut_len {
                            return Err(SmiileError::InvalidIndex);
                        }
                    }
                }
            }
        }

        Ok(())
    }

    pub(crate) fn prepare_clut(&self) -> bool {
        if !matches!(self.info.encoding, Encoding::Lut8) {
            return false;
        }

        unsafe {
            dma2d::load_clut(self.info.lut_len, |index| {
                self.lut_color(index).unwrap_or(0)
            })
        }
    }
}

pub fn render(fb: &mut Framebuffer, smiile: &Smiile, frame: usize, hardware_clut: bool) {
    let Some(pixels) = smiile.frame_data(frame) else {
        return;
    };

    let width = smiile.info.width;
    let height = smiile.info.height;

    match smiile.info.encoding {
        Encoding::Rgb565 => {
            if pixels.as_ptr() as usize & 1 == 0 {
                unsafe {
                    fb.draw_image(pixels.as_ptr().cast::<u16>(), width, height);
                }
            } else {
                for (y, row) in pixels.chunks_exact(width * 2).enumerate() {
                    for (x, bytes) in row.chunks_exact(2).enumerate() {
                        let color = u16::from_le_bytes([bytes[0], bytes[1]]);

                        fb.set_pixel(x, y, color);
                    }
                }
            }
        }

        Encoding::Lut8 => {
            if hardware_clut {
                let success =
                    unsafe { fb.draw_indexed_image(pixels, width, height, smiile.info.lut_len) };

                if success {
                    return;
                }
            }

            for y in 0..height {
                for x in 0..width {
                    let index = pixels[y * width + x] as usize;

                    let color = smiile.lut_color(index).unwrap_or(0);

                    fb.set_pixel(x, y, color);
                }
            }
        }

        Encoding::Lut16 => {
            for y in 0..height {
                for x in 0..width {
                    let offset = (y * width + x) * 2;

                    let index = u16::from_le_bytes([pixels[offset], pixels[offset + 1]]) as usize;

                    let color = smiile.lut_color(index).unwrap_or(0);

                    fb.set_pixel(x, y, color);
                }
            }
        }
    }
}
