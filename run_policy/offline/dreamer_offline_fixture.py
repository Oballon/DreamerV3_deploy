"""Generate identical synthetic inputs and compare native inference outputs.

No hardware, SDK, or simulator required for the offline verifier.
"""
import argparse
import hashlib
import math
import subprocess
from itertools import zip_longest
from pathlib import Path



def generate(path, frames):
    import numpy as np  # Only fixture generation requires NumPy.
    if frames < 4:
        raise ValueError('At least four frames required')
    rng = np.random.default_rng(0)
    rows = []
    for i in range(frames):
        reset = i in (0, frames // 2)
        roll, pitch, yaw = rng.uniform(-.2, .2, 3)
        cr, sr = np.cos(roll), np.sin(roll)
        cp, sp = np.cos(pitch), np.sin(pitch)
        cy, sy = np.cos(yaw), np.sin(yaw)
        rot = np.array([[cy*cp, cy*sp*sr-sy*cr, cy*sp*cr+sy*sr],
                        [sy*cp, sy*sp*sr+cy*cr, sy*sp*cr-cy*sr],
                        [-sp, cp*sr, cp*cr]])
        rows.append(np.concatenate(([int(reset)], rng.uniform(-1,1,3), rot.ravel(),
            np.tile([0.,-.65,1.3],4)+rng.uniform(-.15,.15,12), rng.uniform(-4,4,12),
            rng.gumbel(size=128), rng.normal(size=12))).astype(np.float32))
    with Path(path).open('x') as f:
        np.savetxt(f, np.array(rows), fmt='%.9g', delimiter=' ')
    print(f'Synthetic fixture: {path}, {frames} frames, 2 resets')


def read_rows(path, width):
    """Stream numeric rows; reject malformed, truncated, or nonfinite evidence."""
    with Path(path).open(encoding='utf-8') as stream:
        for line_number, line in enumerate(stream, 1):
            try:
                row = [float(value) for value in line.split()]
            except ValueError:
                raise ValueError(f'Invalid numeric data: {path}:{line_number}')
            if len(row) != width:
                raise ValueError(f'Unexpected dimensions: {path}:{line_number}: {len(row)} != {width}')
            if not all(math.isfinite(value) for value in row):
                raise ValueError(f'Nonfinite data: {path}:{line_number}')
            yield row


def validate_output(row, frame, flag):
    if row[0] != frame or row[1] != flag or row[2] < 0:
        raise ValueError('Frame/reset/time mismatch')
    for start in range(515, 643, 4):
        group = row[start:start + 4]
        if any(x not in (0., 1.) for x in group) or sum(group) != 1.:
            raise ValueError('Invalid categorical state')
    for i in range(12):
        raw, action = row[643 + i], row[655 + i]
        if abs(action - max(-1., min(1., raw))) > 1e-6:
            raise ValueError('Invalid clipped action')
        nominal = (0., -.65, 1.3)[i % 3]
        scale = (.125, .25, .25)[i % 3]
        if abs(row[667 + i] - (nominal + scale * action)) > 1e-6:
            raise ValueError('Invalid joint target')


def percentile(sorted_values, percent):
    pos = (len(sorted_values) - 1) * percent / 100.
    i = int(pos)
    t = pos - i
    return sorted_values[i] * (1. - t) + sorted_values[min(i + 1, len(sorted_values) - 1)] * t


def compare(fixture, reference, actual):
    # Standard library only; safe to use on the Lite3 without installing NumPy.
    flags = [row[0] for row in read_rows(fixture, 177)]
    n = len(flags)
    if n < 4:
        raise ValueError('Unexpected dimensions: fewer than four fixture rows')
    if (any(flag not in (0., 1.) for flag in flags) or flags[0] != 1.
            or flags.count(1.) < 2):
        raise ValueError('Invalid fixture reset sequence')
    blocks = [('deter',3,515,1e-3), ('stoch',515,643,0.),
              ('raw_action',643,655,1e-3), ('clipped_action',655,667,1e-3),
              ('joint_target',667,679,3e-4)]
    maxima = [0.] * len(blocks)
    first_bad = [None] * len(blocks)
    timings = []
    for frame, (flag, ref, got) in enumerate(zip_longest(
            flags, read_rows(reference, 679), read_rows(actual, 679))):
        if flag is None or ref is None or got is None:
            raise ValueError('Unexpected dimensions: frame counts differ')
        validate_output(ref, frame, flag)
        validate_output(got, frame, flag)
        timings.append(got[2])
        for k, (_, begin, end, tol) in enumerate(blocks):
            err = max(abs(ref[i] - got[i]) for i in range(begin, end))
            maxima[k] = max(maxima[k], err)
            if err > tol and first_bad[k] is None:
                first_bad[k] = frame
    for k, (name, _, _, tol) in enumerate(blocks):
        first = first_bad[k] if first_bad[k] is not None else "-"
        print(f'{name:16s} max error={maxima[k]:.8g} limit={tol:g} '
              f'first failing frame={first}')
    timings.sort()
    print('Actual fixed-input inference p50/p95/max ms:',
          [round(percentile(timings, p), 5) for p in (50, 95, 100)])
    if any(frame is not None for frame in first_bad):
        raise SystemExit('FAIL: native inference parity')
    print('PASS: fixed-input native inference parity; not real-robot validation')


def verify_checksums(repo):
    """Verify the checked-in model and fixture before native execution."""
    expected = {
        'policy/dreamerv3/lite3_walk_r256.onnx',
        'policy/dreamerv3/offline_fixture.txt',
    }
    manifest = repo / 'policy/dreamerv3/offline.sha256'
    seen = set()
    for line in manifest.read_text(encoding='utf-8').splitlines():
        parts = line.split()
        if len(parts) != 2:
            raise ValueError('Malformed checksum manifest')
        digest, name = parts
        if name not in expected or name in seen:
            raise ValueError(f'Unexpected or duplicate manifest entry: {name}')
        if len(digest) != 64 or any(c not in '0123456789abcdef' for c in digest):
            raise ValueError(f'Malformed SHA256: {name}')
        actual = hashlib.sha256()
        with (repo / name).open('rb') as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b''):
                actual.update(block)
        if actual.hexdigest() != digest:
            raise ValueError(f'SHA256 mismatch: {name}')
        seen.add(name)
    if seen != expected:
        raise ValueError('Incomplete checksum manifest')
    print('PASS: model and fixture SHA256', flush=True)


def verify(repo, binary, actual):
    """Run only dreamer_offline_check and compare its captured stdout."""
    repo = Path(repo).resolve()
    binary = Path(binary).resolve()
    actual = Path(actual)
    if binary.name != 'dreamer_offline_check':
        raise ValueError('Only the native offline checker is accepted')
    if not binary.is_file():
        raise ValueError(f'Offline checker not found: {binary}')
    model_dir = repo / 'policy/dreamerv3'
    model = model_dir / 'lite3_walk_r256.onnx'
    fixture = model_dir / 'offline_fixture.txt'
    reference = model_dir / 'offline_arm.txt'
    if not reference.is_file():
        raise ValueError(f'ARM reference missing: {reference}')
    verify_checksums(repo)
    # Never overwrite existing evidence, even if an earlier run failed.
    with actual.open('x') as output:
        subprocess.run([str(binary), str(model), str(fixture)],
                       stdout=output, check=True)
    compare(fixture, reference, actual)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest='cmd')
    g = sub.add_parser('generate')
    g.add_argument('--out', required=True)
    g.add_argument('--frames', type=int, default=1000)
    c = sub.add_parser('compare')
    c.add_argument('--fixture', required=True)
    c.add_argument('--reference', required=True)
    c.add_argument('--actual', required=True)
    v = sub.add_parser('verify', help='Verify artifacts, run native offline checker and compare')
    v.add_argument('--binary', required=True, help='Path to dreamer_offline_check')
    v.add_argument('--actual', required=True, help='New path for captured output (must not exist)')
    a = p.parse_args()
    if a.cmd is None:
        p.error('a subcommand is required')
    if a.cmd == 'generate':
        generate(a.out,a.frames)
    elif a.cmd == 'compare':
        compare(a.fixture,a.reference,a.actual)
    else:
        verify(Path(__file__).resolve().parents[2], a.binary, a.actual)
