"""Generate identical synthetic inputs and compare native inference outputs.

No hardware, SDK, or simulator required for the offline verifier.
"""
import argparse
import hashlib
import subprocess
from pathlib import Path

import numpy as np


def generate(path, frames):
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


def compare(fixture, reference, actual):
    inp = np.loadtxt(fixture, ndmin=2)
    ref = np.loadtxt(reference, ndmin=2)
    got = np.loadtxt(actual, ndmin=2)
    n = len(inp)
    if n < 4 or inp.shape != (n,177) or ref.shape != (n,679) or got.shape != ref.shape:
        raise ValueError(f'Unexpected dimensions: {inp.shape}, {ref.shape}, {got.shape}')
    if not all(np.isfinite(x).all() for x in (inp, ref, got)):
        raise ValueError('Nonfinite data')
    flags = inp[:, 0]
    if (not np.isin(flags, [0., 1.]).all() or flags[0] != 1.
            or np.count_nonzero(flags == 1.) < 2):
        raise ValueError('Invalid fixture reset sequence')
    for x in (ref,got):
        if (not np.array_equal(x[:,0],np.arange(n))
                or not np.array_equal(x[:,1],inp[:,0]) or np.any(x[:,2]<0)):
            raise ValueError('Frame/reset/time mismatch')
        if np.any((x[:,515:643]!=0)&(x[:,515:643]!=1)) or not np.all(x[:,515:643].reshape(n,32,4).sum(axis=2)==1):
            raise ValueError('Invalid categorical state')
        if not np.allclose(x[:,655:667],np.clip(x[:,643:655],-1,1),atol=1e-6,rtol=0):
            raise ValueError('Invalid clipped action')
        if not np.allclose(x[:,667:679],np.tile([0.,-.65,1.3],4)+np.tile([.125,.25,.25],4)*x[:,655:667],atol=1e-6,rtol=0):
            raise ValueError('Invalid joint target')
    ok = True
    for name, start, end, tol in [('deter',3,515,1e-3),('stoch',515,643,0.),
        ('raw_action',643,655,1e-3),('clipped_action',655,667,1e-3),('joint_target',667,679,3e-4)]:
        err = np.abs(ref[:,start:end]-got[:,start:end])
        maxerr = float(err.max())
        bad = np.flatnonzero(np.any(err>tol,axis=1))
        print(f'{name:16s} max error={maxerr:.8g} limit={tol:g} '
              f'first failing frame={int(bad[0]) if bad.size else "-"}')
        ok &= not bad.size
    print('Actual fixed-input inference p50/p95/max ms:', np.percentile(got[:,2],[50,95,100]).round(5))
    if not ok:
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
    sub = p.add_subparsers(dest='cmd', required=True)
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
    if a.cmd == 'generate':
        generate(a.out,a.frames)
    elif a.cmd == 'compare':
        compare(a.fixture,a.reference,a.actual)
    else:
        verify(Path(__file__).resolve().parents[2], a.binary, a.actual)
