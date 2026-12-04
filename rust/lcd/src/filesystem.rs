use core::ffi::{CStr, c_char, c_void};

type FileId = *mut c_void;

unsafe extern "C" {
    fn fs_search_files(filename: *const c_char) -> *mut FileId;

    fn fs_get_filesize(file: FileId) -> u32;

    fn fs_get_file_addr(file: FileId) -> *mut c_void;

    fn free(ptr: *mut c_void);
}

pub struct File {
    pub address: *const u8,
    pub len: u32,
}

pub enum FileError {
    NotFound,
    MultipleMatches,
    InvalidFile,
}

impl File {
    pub fn find(filename: &CStr) -> Result<Self, FileError> {
        unsafe {
            let results = fs_search_files(filename.as_ptr());

            if results.is_null() {
                return Err(FileError::NotFound);
            }

            let result = (|| {
                let file = results.read();

                if file.is_null() {
                    return Err(FileError::NotFound);
                }

                if !results.add(1).read().is_null() {
                    return Err(FileError::MultipleMatches);
                }

                let address = fs_get_file_addr(file).cast::<u8>();

                let len = fs_get_filesize(file);

                if address.is_null() || len == 0 {
                    return Err(FileError::InvalidFile);
                }

                Ok(Self {
                    address: address.cast_const(),
                    len,
                })
            })();

            free(results.cast::<c_void>());

            result
        }
    }
}
