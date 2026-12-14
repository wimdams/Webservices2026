use crate::framebuffer::Framebuffer;

const HEADER_SIZE: usize = 16;
const VERTEX_SIZE: usize = 12;
const EDGE_SIZE: usize = 8;

const SIN_ELEV: f32 = 0.42261826;
const COS_ELEV: f32 = 0.9063078;

#[derive(Clone, Copy)]
pub struct Vertex {
    pub x: f32,
    pub y: f32,
    pub z: f32,
}

#[derive(Clone, Copy)]
pub struct Edge {
    pub a: u32,
    pub b: u32,
}

struct Projection {
    xx: f32,
    xz: f32,

    yx: f32,
    yy: f32,
    yz: f32,
}

pub struct Bliss<'a> {
    data: &'a [u8],
    vertex_count: usize,
    edge_count: usize,
}

#[derive(Debug)]
pub enum BlissError {
    InvalidHeader,
    InvalidVertex,
    InvalidEdge,
    DuplicateEdge,
    UnsortedEdges,
}

fn read_u32(data: &[u8], offset: usize) -> Option<u32> {
    let bytes: [u8; 4] = data.get(offset..offset.checked_add(4)?)?.try_into().ok()?;
    Some(u32::from_le_bytes(bytes))
}

fn read_f32(data: &[u8], offset: usize) -> Option<f32> {
    Some(f32::from_bits(read_u32(data, offset)?))
}

impl Projection {
    fn new(angle: f32) -> Self {
        let sin = libm::sinf(angle);
        let cos = libm::cosf(angle);

        const SX: f32 = 0.65 * 119.5;
        const SY: f32 = 0.65 * 135.5;

        Self {
            xx: cos * SX,
            xz: sin * SX,

            yx: -sin * SIN_ELEV * SY,
            yy: -COS_ELEV * SY,
            yz: cos * SIN_ELEV * SY,
        }
    }

    #[inline]
    fn project(&self, v: Vertex) -> (u16, u16) {
        let x = 119.5 + v.x * self.xx + v.z * self.xz;

        let y = 135.5 + v.x * self.yx + v.y * self.yy + v.z * self.yz;

        (x.clamp(0.0, 238.0) as u16, y.clamp(0.0, 271.0) as u16)
    }
}

impl<'a> Bliss<'a> {
    pub fn parse(data: &'a [u8]) -> Result<Self, BlissError> {
        if data.get(0..4) != Some(b"BLIS")
            || data.get(4) != Some(&1)
            || data.get(5..8) != Some(&[0, 0, 0][..])
        {
            return Err(BlissError::InvalidHeader);
        }

        let vertex_count = read_u32(data, 8).ok_or(BlissError::InvalidHeader)? as usize;
        let edge_count = read_u32(data, 12).ok_or(BlissError::InvalidHeader)? as usize;

        let expected_len = vertex_count
            .checked_mul(VERTEX_SIZE)
            .and_then(|n| {
                edge_count
                    .checked_mul(EDGE_SIZE)
                    .and_then(|e| HEADER_SIZE.checked_add(n)?.checked_add(e))
            })
            .ok_or(BlissError::InvalidHeader)?;

        if data.len() != expected_len {
            return Err(BlissError::InvalidHeader);
        }

        let model = Self {
            data,
            vertex_count,
            edge_count,
        };

        for i in 0..vertex_count {
            let v = model.vertex(i).ok_or(BlissError::InvalidVertex)?;

            for c in [v.x, v.y, v.z] {
                if !c.is_finite() || !(-1.0..=1.0).contains(&c) {
                    return Err(BlissError::InvalidVertex);
                }
            }
        }

        let mut previous: Option<(u32, u32)> = None;

        for i in 0..edge_count {
            let e = model.edge(i).ok_or(BlissError::InvalidEdge)?;

            if e.a >= e.b || e.b as usize >= vertex_count {
                return Err(BlissError::InvalidEdge);
            }

            let current = (e.a, e.b);

            if let Some(prev) = previous {
                if current == prev {
                    return Err(BlissError::DuplicateEdge);
                }

                if current < prev {
                    return Err(BlissError::UnsortedEdges);
                }
            }

            previous = Some(current);
        }

        Ok(model)
    }

    pub fn vertex(&self, index: usize) -> Option<Vertex> {
        if index >= self.vertex_count {
            return None;
        }

        let offset = HEADER_SIZE + index * VERTEX_SIZE;

        Some(Vertex {
            x: read_f32(self.data, offset)?,
            y: read_f32(self.data, offset + 4)?,
            z: read_f32(self.data, offset + 8)?,
        })
    }

    pub fn edge(&self, index: usize) -> Option<Edge> {
        if index >= self.edge_count {
            return None;
        }

        let offset = HEADER_SIZE + self.vertex_count * VERTEX_SIZE + index * EDGE_SIZE;

        Some(Edge {
            a: read_u32(self.data, offset)?,
            b: read_u32(self.data, offset + 4)?,
        })
    }

    pub(crate) unsafe fn from_validated(data: &'a [u8]) -> Self {
        Self {
            data,
            vertex_count: read_u32(data, 8).unwrap() as usize,
            edge_count: read_u32(data, 12).unwrap() as usize,
        }
    }
}

const MAX_VERTICES: usize = 2048;

pub fn render(fb: &mut Framebuffer, model: &Bliss, angle: f32, color: u16) {
    if model.vertex_count > MAX_VERTICES {
        return;
    }

    let projection = Projection::new(angle);

    let mut projected = [(0u16, 0u16); MAX_VERTICES];

    for (i, dst) in projected.iter_mut().take(model.vertex_count).enumerate() {
        if let Some(vertex) = model.vertex(i) {
            *dst = projection.project(vertex);
        }
    }

    for i in 0..model.edge_count {
        let Some(edge) = model.edge(i) else {
            continue;
        };

        let (x0, y0) = projected[edge.a as usize];
        let (x1, y1) = projected[edge.b as usize];

        fb.draw_line(
            x0 as usize,
            y0 as usize,
            x1 as usize,
            y1 as usize,
            1,
            240,
            272,
            color,
        );
    }
}
