//! FAT32 boot-sector sanity and free-space, with no I/O.
//!
//! The firmware reads the card's first sector (the boot sector / BPB) and,
//! if it wants free space, the FSInfo sector, and hands the bytes here. This
//! module checks the geometry is a sane FAT32 and works out the capacity,
//! cluster size, data-cluster count and free space. It is a plain reading of
//! the public FAT specification, not a full file-system driver.
//!
//! Source: Microsoft's "FAT: General Overview of On-Disk Format" (the
//! public FAT32 specification), read for the BPB field offsets, the
//! FAT12/16/32 cluster-count rule (a volume with 65525 or more data clusters
//! is FAT32), and the FSInfo sector layout and signatures. Field tables are
//! rebuilt from that document in our own words; no code was read. Cited in
//! `docs/PROVENANCE.md`.

/// A sane FAT32 geometry read from a boot sector.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Fat32 {
    /// Bytes per sector (512, 1024, 2048 or 4096).
    pub bytes_per_sector: u32,
    /// Sectors per cluster (a power of two, 1..=128).
    pub sectors_per_cluster: u32,
    /// Reserved sectors before the first FAT.
    pub reserved_sectors: u32,
    /// Number of FATs (1 or 2).
    pub num_fats: u32,
    /// Sectors in one FAT.
    pub fat_sectors: u32,
    /// Total sectors in the volume.
    pub total_sectors: u32,
    /// First cluster of the root directory.
    pub root_cluster: u32,
    /// Sector number of the FSInfo structure.
    pub fsinfo_sector: u32,
    /// Count of data clusters (>= 65525 for a real FAT32).
    pub total_clusters: u64,
}

/// Free-space fields from the FSInfo sector.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FsInfo {
    /// Last known free cluster count, or `None` if the card marks it
    /// unknown (`0xFFFF_FFFF`).
    pub free_clusters: Option<u32>,
    /// Hint for the next free cluster, or `None` if unknown.
    pub next_free: Option<u32>,
}

/// Why a boot sector or FSInfo sector was rejected.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum FatError {
    /// The buffer is smaller than a 512-byte sector.
    Short,
    /// The `0x55 0xAA` boot signature is missing.
    BadSignature,
    /// Bytes per sector is not 512, 1024, 2048 or 4096.
    BadBytesPerSector,
    /// Sectors per cluster is not a power of two in 1..=128, or the cluster
    /// is larger than 64 KiB.
    BadSectorsPerCluster,
    /// The FAT count is not 1 or 2.
    BadFatCount,
    /// No reserved sectors (FAT32 needs at least one).
    NoReservedSectors,
    /// Not FAT32: a FAT12/16 field is non-zero (root entries, 16-bit totals
    /// or 16-bit FAT size).
    NotFat32,
    /// A total or FAT size is zero, or the data region is empty or runs past
    /// the volume.
    BadTotals,
    /// Fewer than 65525 data clusters: by the specification this volume is
    /// FAT12 or FAT16, not FAT32.
    TooFewClusters,
}

/// Lowest data-cluster count the FAT specification calls FAT32.
pub const FAT32_MIN_CLUSTERS: u64 = 65525;

impl Fat32 {
    /// Bytes in one cluster.
    pub fn cluster_bytes(&self) -> u64 {
        u64::from(self.bytes_per_sector) * u64::from(self.sectors_per_cluster)
    }

    /// The volume's total size in bytes (what the card claims to hold).
    pub fn capacity_bytes(&self) -> u64 {
        u64::from(self.total_sectors) * u64::from(self.bytes_per_sector)
    }

    /// The first data sector (after the reserved area and the FATs).
    pub fn data_start_sector(&self) -> u64 {
        u64::from(self.reserved_sectors) + u64::from(self.num_fats) * u64::from(self.fat_sectors)
    }

    /// Free space in bytes, or `None` if the card does not record it.
    pub fn free_bytes(&self, info: &FsInfo) -> Option<u64> {
        let free = info.free_clusters?;
        // A free count larger than the data clusters is nonsense; ignore it.
        if u64::from(free) > self.total_clusters {
            return None;
        }
        Some(u64::from(free) * self.cluster_bytes())
    }

    /// Whether the volume fits inside a device of `device_total_sectors`
    /// real sectors. A FAT that claims more sectors than the device holds is
    /// itself a sign of a fake-capacity card; the firmware can pass the
    /// device's reported sector count to check it cheaply, before any probe.
    pub fn fits_device(&self, device_total_sectors: u64) -> bool {
        u64::from(self.total_sectors) <= device_total_sectors
    }
}

/// Parse and sanity-check a FAT32 boot sector (`buf` is at least 512 bytes).
pub fn parse_boot_sector(buf: &[u8]) -> Result<Fat32, FatError> {
    if buf.len() < 512 {
        return Err(FatError::Short);
    }
    if u16_at(buf, 510) != Some(0xAA55) {
        return Err(FatError::BadSignature);
    }

    let bps = u32::from(u16_at(buf, 0x0B).ok_or(FatError::Short)?);
    if !matches!(bps, 512 | 1024 | 2048 | 4096) {
        return Err(FatError::BadBytesPerSector);
    }

    let spc = u32::from(u8_at(buf, 0x0D).ok_or(FatError::Short)?);
    if spc == 0 || !spc.is_power_of_two() || spc > 128 {
        return Err(FatError::BadSectorsPerCluster);
    }
    if bps * spc > 64 * 1024 {
        return Err(FatError::BadSectorsPerCluster);
    }

    let reserved = u32::from(u16_at(buf, 0x0E).ok_or(FatError::Short)?);
    if reserved == 0 {
        return Err(FatError::NoReservedSectors);
    }

    let num_fats = u32::from(u8_at(buf, 0x10).ok_or(FatError::Short)?);
    if !(1..=2).contains(&num_fats) {
        return Err(FatError::BadFatCount);
    }

    // FAT32 markers: these three must all be zero.
    let root_entries = u16_at(buf, 0x11).ok_or(FatError::Short)?;
    let total16 = u16_at(buf, 0x13).ok_or(FatError::Short)?;
    let fat16 = u16_at(buf, 0x16).ok_or(FatError::Short)?;
    if root_entries != 0 || total16 != 0 || fat16 != 0 {
        return Err(FatError::NotFat32);
    }

    let total32 = u32_at(buf, 0x20).ok_or(FatError::Short)?;
    let fat32 = u32_at(buf, 0x24).ok_or(FatError::Short)?;
    if total32 == 0 || fat32 == 0 {
        return Err(FatError::BadTotals);
    }

    let root_cluster = u32_at(buf, 0x2C).ok_or(FatError::Short)?;
    let fsinfo_sector = u32::from(u16_at(buf, 0x30).ok_or(FatError::Short)?);

    // Data region, in u64 so a large FAT size cannot overflow.
    let data_start = u64::from(reserved) + u64::from(num_fats) * u64::from(fat32);
    let total = u64::from(total32);
    if data_start >= total {
        return Err(FatError::BadTotals);
    }
    let data_sectors = total - data_start;
    let total_clusters = data_sectors / u64::from(spc);
    if total_clusters < FAT32_MIN_CLUSTERS {
        return Err(FatError::TooFewClusters);
    }

    Ok(Fat32 {
        bytes_per_sector: bps,
        sectors_per_cluster: spc,
        reserved_sectors: reserved,
        num_fats,
        fat_sectors: fat32,
        total_sectors: total32,
        root_cluster,
        fsinfo_sector,
        total_clusters,
    })
}

/// FSInfo lead signature `"RRaA"`.
const FSINFO_LEAD: u32 = 0x4161_5252;
/// FSInfo struct signature `"rrAa"`.
const FSINFO_STRUCT: u32 = 0x6141_7272;
/// FSInfo trail signature.
const FSINFO_TRAIL: u32 = 0xAA55_0000;

/// Parse the FSInfo sector for the free-cluster count and next-free hint.
pub fn parse_fsinfo(buf: &[u8]) -> Result<FsInfo, FatError> {
    if buf.len() < 512 {
        return Err(FatError::Short);
    }
    if u32_at(buf, 0) != Some(FSINFO_LEAD)
        || u32_at(buf, 0x1E4) != Some(FSINFO_STRUCT)
        || u32_at(buf, 0x1FC) != Some(FSINFO_TRAIL)
    {
        return Err(FatError::BadSignature);
    }
    let free = u32_at(buf, 0x1E8).ok_or(FatError::Short)?;
    let next = u32_at(buf, 0x1EC).ok_or(FatError::Short)?;
    Ok(FsInfo {
        free_clusters: (free != 0xFFFF_FFFF).then_some(free),
        next_free: (next != 0xFFFF_FFFF).then_some(next),
    })
}

fn u8_at(buf: &[u8], at: usize) -> Option<u8> {
    buf.get(at).copied()
}

fn u16_at(buf: &[u8], at: usize) -> Option<u16> {
    let s = buf.get(at..at + 2)?;
    let mut a = [0u8; 2];
    a.copy_from_slice(s);
    Some(u16::from_le_bytes(a))
}

fn u32_at(buf: &[u8], at: usize) -> Option<u32> {
    let s = buf.get(at..at + 4)?;
    let mut a = [0u8; 4];
    a.copy_from_slice(s);
    Some(u32::from_le_bytes(a))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Build a minimal, sane FAT32 boot sector for the tests.
    fn boot(bps: u16, spc: u8, reserved: u16, num_fats: u8, fat32: u32, total32: u32) -> [u8; 512] {
        let mut b = [0u8; 512];
        b[0x0B..0x0D].copy_from_slice(&bps.to_le_bytes());
        b[0x0D] = spc;
        b[0x0E..0x10].copy_from_slice(&reserved.to_le_bytes());
        b[0x10] = num_fats;
        b[0x24..0x28].copy_from_slice(&fat32.to_le_bytes());
        b[0x20..0x24].copy_from_slice(&total32.to_le_bytes());
        b[0x2C..0x30].copy_from_slice(&2u32.to_le_bytes()); // root cluster
        b[0x30..0x32].copy_from_slice(&1u16.to_le_bytes()); // fsinfo sector
        b[510] = 0x55;
        b[511] = 0xAA;
        b
    }

    fn fsinfo(free: u32, next: u32) -> [u8; 512] {
        let mut b = [0u8; 512];
        b[0..4].copy_from_slice(&FSINFO_LEAD.to_le_bytes());
        b[0x1E4..0x1E8].copy_from_slice(&FSINFO_STRUCT.to_le_bytes());
        b[0x1E8..0x1EC].copy_from_slice(&free.to_le_bytes());
        b[0x1EC..0x1F0].copy_from_slice(&next.to_le_bytes());
        b[0x1FC..0x200].copy_from_slice(&FSINFO_TRAIL.to_le_bytes());
        b
    }

    #[test]
    fn parses_a_sane_card() {
        // ~1 GiB: 512 B/sector, 8 sectors/cluster, 2 FATs of 2048 sectors.
        let total = 2_097_152u32; // 1 GiB / 512
        let b = boot(512, 8, 32, 2, 2048, total);
        let g = parse_boot_sector(&b).expect("sane");
        assert_eq!(g.bytes_per_sector, 512);
        assert_eq!(g.cluster_bytes(), 4096);
        assert_eq!(g.capacity_bytes(), u64::from(total) * 512);
        assert!(g.total_clusters >= FAT32_MIN_CLUSTERS);
        // data = total - (32 + 2*2048); clusters = data / 8
        let expect = (u64::from(total) - (32 + 2 * 2048)) / 8;
        assert_eq!(g.total_clusters, expect);
    }

    #[test]
    fn free_space_from_fsinfo() {
        let g = parse_boot_sector(&boot(512, 8, 32, 2, 2048, 2_097_152)).expect("sane");
        let info = parse_fsinfo(&fsinfo(100_000, 50)).expect("sane");
        assert_eq!(info.free_clusters, Some(100_000));
        assert_eq!(g.free_bytes(&info), Some(100_000 * 4096));
        // Unknown free count -> None.
        let unknown = parse_fsinfo(&fsinfo(0xFFFF_FFFF, 0xFFFF_FFFF)).expect("sane");
        assert_eq!(unknown.free_clusters, None);
        assert_eq!(g.free_bytes(&unknown), None);
    }

    #[test]
    fn nonsense_free_count_ignored() {
        let g = parse_boot_sector(&boot(512, 8, 32, 2, 2048, 2_097_152)).expect("sane");
        // More free clusters than exist: ignored.
        let info = parse_fsinfo(&fsinfo(u32::MAX - 1, 0)).expect("sane");
        assert_eq!(g.free_bytes(&info), None);
    }

    #[test]
    fn rejects_bad_geometry() {
        let mut b = boot(512, 8, 32, 2, 2048, 2_097_152);
        b[510] = 0; // kill the signature
        assert_eq!(parse_boot_sector(&b), Err(FatError::BadSignature));

        assert_eq!(
            parse_boot_sector(&boot(500, 8, 32, 2, 2048, 2_097_152)),
            Err(FatError::BadBytesPerSector)
        );
        assert_eq!(
            parse_boot_sector(&boot(512, 3, 32, 2, 2048, 2_097_152)),
            Err(FatError::BadSectorsPerCluster)
        );
        assert_eq!(
            parse_boot_sector(&boot(512, 8, 0, 2, 2048, 2_097_152)),
            Err(FatError::NoReservedSectors)
        );
        assert_eq!(
            parse_boot_sector(&boot(512, 8, 32, 3, 2048, 2_097_152)),
            Err(FatError::BadFatCount)
        );
    }

    #[test]
    fn rejects_fat16_markers() {
        let mut b = boot(512, 8, 32, 2, 2048, 2_097_152);
        b[0x11] = 0x10; // non-zero root entries
        assert_eq!(parse_boot_sector(&b), Err(FatError::NotFat32));
    }

    #[test]
    fn rejects_too_few_clusters() {
        // Small volume -> FAT12/16 range.
        let b = boot(512, 8, 32, 2, 32, 100_000);
        assert_eq!(parse_boot_sector(&b), Err(FatError::TooFewClusters));
    }

    #[test]
    fn rejects_data_region_past_end() {
        // FAT size so large the data region runs off the end.
        let b = boot(512, 8, 32, 2, 2_000_000, 1_000_000);
        assert_eq!(parse_boot_sector(&b), Err(FatError::BadTotals));
    }

    #[test]
    fn fits_device_flags_overclaim() {
        let g = parse_boot_sector(&boot(512, 8, 32, 2, 2048, 2_097_152)).expect("sane");
        assert!(g.fits_device(2_097_152));
        assert!(g.fits_device(4_000_000));
        assert!(!g.fits_device(1_000_000)); // FAT claims more than the device
    }

    #[test]
    fn short_buffers_rejected() {
        assert_eq!(parse_boot_sector(&[0u8; 100]), Err(FatError::Short));
        assert_eq!(parse_fsinfo(&[0u8; 100]), Err(FatError::Short));
    }
}
