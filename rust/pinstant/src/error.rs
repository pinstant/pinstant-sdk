//! `Error`: a negative `PIN_E_*` code from the kernel or libpin.
//!
//! SPDX-License-Identifier: MIT

use core::fmt;
use pinstant_sys as ffi;

#[derive(Clone, Copy, PartialEq, Eq)]
pub struct Error(pub i32);

pub type Result<T> = core::result::Result<T, Error>;

impl Error {
    pub const INVAL: Error = Error(ffi::PIN_E_INVAL);
    pub const NOSYS: Error = Error(ffi::PIN_E_NOSYS);
    pub const NOMEM: Error = Error(ffi::PIN_E_NOMEM);
    pub const NOENT: Error = Error(ffi::PIN_E_NOENT);
    pub const EXIST: Error = Error(ffi::PIN_E_EXIST);
    pub const ACCES: Error = Error(ffi::PIN_E_ACCES);
    pub const IO: Error = Error(ffi::PIN_E_IO);
    pub const NOSPC: Error = Error(ffi::PIN_E_NOSPC);
    pub const BADF: Error = Error(ffi::PIN_E_BADF);
    pub const TIMEDOUT: Error = Error(ffi::PIN_E_TIMEDOUT);
    pub const BUSY: Error = Error(ffi::PIN_E_BUSY);
    pub const GPU_HUNG: Error = Error(ffi::PIN_E_GPU_HUNG);
    pub const NOTDIR: Error = Error(ffi::PIN_E_NOTDIR);
    pub const ISDIR: Error = Error(ffi::PIN_E_ISDIR);
    pub const NAMETOOLONG: Error = Error(ffi::PIN_E_NAMETOOLONG);
    pub const GONE: Error = Error(ffi::PIN_E_GONE);
    pub const AGAIN: Error = Error(ffi::PIN_E_AGAIN);
    /// rc9: not supported for this kind of program (e.g. suspend for a modal app).
    pub const NOTSUP: Error = Error(-23);

    /// `Ok(v)` for `v >= 0`, else `Err(Error(v))`.
    pub fn check(v: i64) -> Result<i64> {
        if v >= 0 {
            Ok(v)
        } else {
            Err(Error(v as i32))
        }
    }

    pub fn name(self) -> &'static str {
        match self.0 {
            -1 => "PIN_E_INVAL",
            -2 => "PIN_E_NOSYS",
            -3 => "PIN_E_NOMEM",
            -4 => "PIN_E_NOENT",
            -5 => "PIN_E_EXIST",
            -6 => "PIN_E_ACCES",
            -7 => "PIN_E_IO",
            -8 => "PIN_E_NOSPC",
            -9 => "PIN_E_BADF",
            -10 => "PIN_E_TIMEDOUT",
            -11 => "PIN_E_BUSY",
            -12 => "PIN_E_GPU_HUNG",
            -13 => "PIN_E_NOTDIR",
            -14 => "PIN_E_ISDIR",
            -15 => "PIN_E_NAMETOOLONG",
            -16 => "PIN_E_GONE",
            -17 => "PIN_E_AGAIN",
            -18 => "PIN_E_NOTCONN",
            -19 => "PIN_E_REFUSED",
            -20 => "PIN_E_RESET",
            -21 => "PIN_E_EOF",
            -22 => "PIN_E_NOTFOUND",
            -23 => "PIN_E_NOTSUP",
            _ => "PIN_E_?",
        }
    }
}

impl fmt::Debug for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{} ({})", self.name(), self.0)
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        fmt::Debug::fmt(self, f)
    }
}
