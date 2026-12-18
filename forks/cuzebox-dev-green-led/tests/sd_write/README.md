# Writable SD regression tests

`run.sh` builds headless tests for CUzeBox's host filesystem and virtual FAT16 SD implementation.

Coverage includes:

- existing-file writes with `SdAllowNewFiles=0`
- blocked creation/growth while the option is disabled
- create, grow, shrink, rename, delete, and root directory-slot reuse
- 4 GiB aggregate writable-SD cap, including recursive host-directory accounting
- traversal and symlink/reparse-point containment checks
- import of existing nested host directory trees as FAT16 subdirectories
- FAT16 `.` / `..` directory entries and nested file reads
- guest-created directories where their cluster is initialized before the parent entry is linked
- guest file data written before its directory entry is linked
- nested create, rename, delete, and descendant remapping after a parent-directory rename
- variable-length VFAT savestate serialization/restoration of sparse directory sectors and nested host mappings

Regular file contents are not copied into VFAT RAM. They continue to stream directly to host files. Only FAT system metadata plus sparse guest-written/unmapped sectors and directory sectors are retained by the VFAT layer.
