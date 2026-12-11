//! Retain synthesized PCM until the transport accepts it. SPDX-License-Identifier: MIT
pub struct Pending<const N: usize> {
    samples: [i16; N],
    offset: usize,
    len: usize,
}
impl<const N: usize> Pending<N> {
    pub const fn new() -> Self { Self { samples: [0; N], offset: 0, len: 0 } }
    pub fn is_empty(&self) -> bool { self.offset == self.len }
    pub fn fill(&mut self, n: usize, render: impl FnOnce(&mut [i16])) {
        assert!(self.is_empty() && n <= N);
        render(&mut self.samples[..n]); self.offset = 0; self.len = n;
    }
    pub fn flush(&mut self, write: impl FnOnce(&[i16]) -> usize) {
        if self.is_empty() { return; }
        let n = write(&self.samples[self.offset..self.len]);
        self.offset += n.min(self.len - self.offset);
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn short_and_zero_writes_keep_exact_remainder() {
        let mut p = Pending::<8>::new();
        p.fill(5, |s| s.copy_from_slice(&[10, 20, 30, 40, 50]));
        p.flush(|s| { assert_eq!(s, &[10, 20, 30, 40, 50]); 2 });
        p.flush(|s| { assert_eq!(s, &[30, 40, 50]); 0 });
        p.flush(|s| { assert_eq!(s, &[30, 40, 50]); 1 });
        p.flush(|s| { assert_eq!(s, &[40, 50]); 2 });
        assert!(p.is_empty());
        p.flush(|_| panic!("empty buffer must not call transport"));
        p.fill(2, |s| s.copy_from_slice(&[60, 70]));
        p.flush(|s| { assert_eq!(s, &[60, 70]); 2 });
        assert!(p.is_empty());
    }
}
