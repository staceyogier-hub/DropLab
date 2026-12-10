# tools — host-side utilities

## adis_decode (binary log → DropLab CSV)
The node writes a compact binary stream (framing defined in `include/core/logging.h`). A host
converter turns a logged file into the exact DropLab CSV schema (Rule 5):

```
node_id, t_s, ax_g, ay_g, az_g, roll_deg, pitch_deg, yaw_deg, alt_m, vz_mps, tension_kN
```

**Not written yet.** It is the first host-side deliverable after the log record format (v1) is
confirmed (see open questions in `../CLAUDE.md`). It will:

- read the `FileHeader` (magic/version, node id, role, sample rate, timebase source + estimated
  error) and each length-prefixed, CRC16-protected record;
- skip and report any record failing CRC (e.g. a tail truncated by power loss on impact) rather than
  aborting;
- for a TENSION node, emit **one `node_id` per channel** (`SLING-L1`..`SLING-L4`, `SLING-APEX`);
- derive `roll/pitch/yaw` and `vz_mps` from the logged raw IMU/GNSS samples (fusion stays off the
  node — to be confirmed);
- surface the recorded overrun count so dropped samples are visible, never silent (Rule 4).

Because `core/logging.h` is framework-free and host-compiled, the converter can share or mirror that
framing directly, keeping the on-disk format single-sourced.

The implementation language (a small C++ tool reusing `lib/core`, or a standalone Python reader) is
an open choice — see CLAUDE.md.
