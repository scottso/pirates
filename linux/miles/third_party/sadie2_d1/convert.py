#!/usr/bin/env python3
"""Makes hrtf_sadie2_d1_22k.h from the SADIE II database, subject D1 (a Neumann KU100 dummy head).

Run once by a developer, never at build time; the header is checked in and the source file is not:

    python3 -m venv venv && venv/bin/pip install h5py scipy numpy
    venv/bin/python convert.py            # downloads D1_HRIR_SOFA.zip from Zenodo (record 12092466), checks it

    --zip PATH    use a copy of that zip instead of downloading it (its md5 is still checked)
    --out PATH    where the header goes (default: next to this script)

What it does to the 48 kHz, 256 tap HRIRs: resamples to 22050 Hz (resample_poly 147/320, which does not trim the
leading part of the response, so the interaural delays stay), pads to 128 taps, keeps the rings at -45..75 degrees
every 15 with 80 azimuths each (the native point nearest each multiple of 4.5 degrees) plus the +90 degree pole, 721 directions,
and stores them as int16 with one scale for the whole table.
"""
import argparse
import hashlib
import io
import os
import sys
import urllib.request
import zipfile

import h5py
import numpy as np
from scipy.signal import resample_poly

ZIP_URL = "https://zenodo.org/records/12092466/files/D1_HRIR_SOFA.zip?download=1"
ZIP_MD5 = "4850c1eb8e63e2d4f605edcdb4d5c883"
MEMBER = "D1_HRIR_SOFA/D1_48K_24bit_256tap_FIR_SOFA.sofa"
# The same file from the sofacoustics collection (sadie/D1_48K_24bit_256tap_FIR_SOFA.sofa) has this hash; its HRIRs
# are identical to the zip member's.
SOFACOUSTICS_SHA256 = "e6c72a84dd947b5ef75438ab96a9c2a32ed10f033472b9c4c11a49aff00a8a31"

SRC_RATE, DST_RATE = 48000, 22050
UP, DOWN = 147, 320  # 22050 / 48000
TAPS = 128
RINGS = [-45, -30, -15, 0, 15, 30, 45, 60, 75]
AZIMUTHS = 80


def fetch(zip_path):
    if zip_path:
        data = open(zip_path, "rb").read()
    else:
        print("downloading", ZIP_URL, file=sys.stderr)
        data = urllib.request.urlopen(ZIP_URL).read()
    md5 = hashlib.md5(data).hexdigest()
    if md5 != ZIP_MD5:
        sys.exit("md5 of the zip is %s, expected %s" % (md5, ZIP_MD5))
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        sofa = z.read(MEMBER)
    return sofa, hashlib.sha256(sofa).hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--zip")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "hrtf_sadie2_d1_22k.h"))
    args = ap.parse_args()

    sofa, sofa_sha = fetch(args.zip)
    f = h5py.File(io.BytesIO(sofa), "r")
    ir = f["Data.IR"][:]  # (8802, 2, 256): receiver 0 is the left ear, 1 the right
    pos = f["SourcePosition"][:]  # azimuth (counter-clockwise, 90 is the listener's left), elevation, metres
    assert f["Data.SamplingRate"][0] == SRC_RATE and ir.shape[2] == 256

    out = resample_poly(ir, UP, DOWN, axis=-1)
    assert out.shape[2] <= TAPS
    out = np.pad(out, ((0, 0), (0, 0), (0, TAPS - out.shape[2])))

    rows = []
    for ring in RINGS:
        idx = np.where(np.abs(pos[:, 1] - ring) < 1e-6)[0]
        assert len(idx) == 400, (ring, len(idx))
        # The native points are every whole degree (360) and 40 more at the Ambisonic loudspeaker directions, not
        # a regular 0.9 degrees: the nearest native point to each multiple of 4.5 degrees is taken (0.5 degrees off
        # at most, well under what the 4.5 degree grid and the interpolation resolve).
        for a in range(AZIMUTHS):
            want = a * 360.0 / AZIMUTHS
            d = np.abs((pos[idx, 0] - want + 180.0) % 360.0 - 180.0)
            j = int(np.argmin(d))
            assert d[j] <= 0.5 + 1e-6, (ring, want, d[j])
            rows.append(idx[j])
    pole = np.where(np.abs(pos[:, 1] - 90.0) < 1e-6)[0]
    assert len(pole) == 1
    rows.append(pole[0])
    table = out[rows]  # (721, 2, 128)

    # Check the azimuth convention: at +90 the source is on the left, so the left ear must be the louder.
    i = RINGS.index(0) * AZIMUTHS + 20  # 20 * 4.5 = 90 degrees
    left, right = (table[i, 0] ** 2).sum(), (table[i, 1] ** 2).sum()
    assert left > right, "azimuth +90 is not the left ear's side"
    print("az +90: left ear energy %.3f, right %.3f" % (left, right), file=sys.stderr)

    peak = float(np.abs(table).max())
    scale = peak / 32767.0
    q = np.round(table / scale).astype(np.int16)

    lines = []
    for d in range(q.shape[0]):
        for ear in range(2):
            lines.append("    " + ",".join(str(int(v)) for v in q[d, ear]) + ",")
    text = HEADER.format(sofa_sha=sofa_sha, zip_md5=ZIP_MD5, scofa=SOFACOUSTICS_SHA256, member=MEMBER,
                         rings_m1=len(RINGS) - 1, azimuths_m1=AZIMUTHS - 1, pole=q.shape[0] - 1,
                         ring_list_f=", ".join("%d.0f" % r for r in RINGS), taps=TAPS, rings=len(RINGS),
                         azimuths=AZIMUTHS, directions=q.shape[0], scale=repr(scale), peak=peak,
                         ring_list=", ".join(str(r) for r in RINGS))
    text += "\n".join(lines) + "\n};\n\n}  // namespace hrtfdata\n"
    with open(args.out, "w", newline="\n") as o:
        o.write(text)
    print("wrote", args.out, q.shape, "scale", scale, file=sys.stderr)


HEADER = """// Generated by linux/miles/third_party/sadie2_d1/convert.py; do not edit.
//
// HRIRs of the SADIE II database, subject D1 (a Neumann KU100 dummy head), University of York.
//   https://www.york.ac.uk/sadie-project/database.html
//   Copyright 2018, University of York. All measurements are Copyright University of York.
//   Licensed under the Apache License, Version 2.0 (LICENSE.txt next to this file).
//   Armstrong, Thresh, Murphy, Kearney, "A Perceptual Evaluation of Individual and Non-Individual HRTFs: A Case Study
//   of the SADIE II Database", Applied Sciences 8(11), 2029 (2018), doi:10.3390/app8112029
//
// Source: Zenodo record 12092466, D1_HRIR_SOFA.zip (md5 {zip_md5}), member
//   {member}
//   (sha256 {sofa_sha}; the sofacoustics collection's copy of the same
//   HRIRs, sadie/D1_48K_24bit_256tap_FIR_SOFA.sofa, has sha256 {scofa}).
//
// MODIFIED (Apache License 2.0, section 4(b)): this is not the original data. convert.py resampled the 48000 Hz,
// 256 tap HRIRs to 22050 Hz (scipy.signal.resample_poly 147/320, the leading part of each response kept so the
// interaural delays stay), padded them to {taps} taps, kept {rings} rings of elevation ({ring_list} degrees) with
// {azimuths} azimuths each (the database's point nearest each multiple of 4.5 degrees, never more than 0.5 degrees off) and the +90 degree pole,
// {directions} directions, and quantised them to int16 with one scale for the whole table.
//
// Layout: kHrtfIr[direction][ear][tap], ear 0 the left ear, 1 the right; direction = ring * {azimuths} + azimuth for
// ring 0..{rings_m1} (elevation kHrtfRingElevation[ring]) and azimuth 0..{azimuths_m1} at kHrtfAzimuthStep degrees
// each, then direction {pole} the pole (elevation 90, one response). The azimuth is the database's (SOFA's): counter-
// clockwise seen from above, 0 ahead, 90 the listener's left (checked by convert.py: the left ear is the louder
// there). The renderer turns its azimuth, positive to the right, around. The float value of a tap is
// kHrtfIr * kHrtfScale (the largest tap of the table, {peak:.4f}, is 32767).
#pragma once

#include <stdint.h>

namespace hrtfdata {{

const int kHrtfTaps = {taps};
const int kHrtfRings = {rings};
const int kHrtfAzimuths = {azimuths};
const int kHrtfDirections = {directions};
const float kHrtfAzimuthStep = 4.5f;
const float kHrtfScale = {scale}f;
const float kHrtfRingElevation[kHrtfRings] = {{{ring_list_f}}};

static const int16_t kHrtfIr[kHrtfDirections][2][kHrtfTaps] = {{
"""


if __name__ == "__main__":
    main()
