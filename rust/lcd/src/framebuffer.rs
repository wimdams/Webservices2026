use crate::dma2d;

pub struct Framebuffer {
    ptr: *mut u16,
    width: usize,
    height: usize,
}

impl Framebuffer {
    /// # Safety
    /// ptr must refer to a writable framebuffer of at least
    /// width * height u16 pixels for the lifetime of this object.
    pub unsafe fn new(ptr: *mut u16, width: usize, height: usize) -> Self {
        Self { ptr, width, height }
    }

    pub fn set_pixel(&mut self, x: usize, y: usize, color: u16) {
        if x >= self.width || y >= self.height {
            return;
        }

        unsafe {
            self.ptr.add(y * self.width + x).write_volatile(color);
        }
    }

    pub fn clear(&mut self, color: u16) {
        self.fill_rect(0, 0, self.width, self.height, color);
    }

    pub fn fill_rect(&mut self, x: usize, y: usize, width: usize, height: usize, color: u16) {
        let x_end = x.saturating_add(width).min(self.width);
        let y_end = y.saturating_add(height).min(self.height);

        if x >= x_end || y >= y_end {
            return;
        }

        let width = x_end - x;
        let height = y_end - y;

        if width * height >= 128 {
            let address = unsafe { self.ptr.add(y * self.width + x) };

            let success = unsafe { dma2d::fill(address, self.width, width, height, color) };

            if success {
                return;
            }
        }

        for py in y..y_end {
            for px in x..x_end {
                self.set_pixel(px, py, color);
            }
        }
    }

    pub fn draw_line(
        &mut self,
        x1: usize,
        y1: usize,
        x2: usize,
        y2: usize,
        thickness: usize,
        width: usize,
        height: usize,
        color: u16,
    ) {
        if width == 0 || height == 0 {
            return;
        }

        let (mut x, mut y) = (x1 as isize, y1 as isize);
        let (x2, y2) = (x2 as isize, y2 as isize);

        let dx = (x2 - x).abs();
        let sx = if x < x2 { 1 } else { -1 };
        let dy = -(y2 - y).abs();
        let sy = if y < y2 { 1 } else { -1 };
        let mut error = dx + dy;

        let brush = thickness.max(1) as isize;
        let before = (brush - 1) / 2;
        let after = brush / 2;

        loop {
            for oy in -before..=after {
                for ox in -before..=after {
                    let px = x + ox;
                    let py = y + oy;

                    if px >= 0 && py >= 0 && px < width as isize && py < height as isize {
                        self.set_pixel(px as usize, py as usize, color);
                    }
                }
            }

            if x == x2 && y == y2 {
                break;
            }

            let twice_error = 2 * error;

            if twice_error >= dy {
                error += dy;
                x += sx;
            }
            if twice_error <= dx {
                error += dx;
                y += sy;
            }
        }
    }

    /// # Safety
    /// `data` must point to at least width * height readable u16
    /// pixels, and must not alias framebuffer memory being written.
    pub unsafe fn draw_image(&mut self, data: *const u16, width: usize, height: usize) {
        let copy_width = width.min(self.width);
        let copy_height = height.min(self.height);

        if copy_width == 0 || copy_height == 0 {
            return;
        }

        if copy_width * copy_height >= 128 {
            let success = unsafe {
                dma2d::copy_rgb565(data, self.ptr, width, self.width, copy_width, copy_height)
            };

            if success {
                return;
            }
        }

        for y in 0..copy_height {
            unsafe {
                let src = data.add(y * width);
                let dst = self.ptr.add(y * self.width);

                for x in 0..copy_width {
                    dst.add(x).write_volatile(src.add(x).read());
                }
            }
        }
    }

    /// # Safety
    /// The correct hardware CLUT must be loaded.
    /// All indices must be valid for that CLUT.
    /// Source and destination must be DMA-accessible.
    /// Source and destination must not overlap.
    pub unsafe fn draw_indexed_image(
        &mut self,
        pixels: &[u8],
        width: usize,
        height: usize,
        lut_len: usize,
    ) -> bool {
        if width > self.width
            || height > self.height
            || width.checked_mul(height) != Some(pixels.len())
        {
            return false;
        }

        unsafe {
            dma2d::copy_lut8(
                pixels.as_ptr(),
                self.ptr,
                self.width,
                width,
                height,
                lut_len,
            )
        }
    }
}
