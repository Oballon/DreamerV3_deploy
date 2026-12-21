"""Regression tests for offline validation, using synthetic data only."""
import contextlib
import hashlib
import io
import subprocess
import tempfile
import unittest
from pathlib import Path

import numpy as np

from dreamer_offline_fixture import compare, generate, verify, verify_checksums


class OfflineValidationTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.repo = Path(self.tmp.name)
        self.model_dir = self.repo / 'policy/dreamerv3'
        self.model_dir.mkdir(parents=True)
        self.model = self.model_dir / 'lite3_walk_r256.onnx'
        self.model.write_bytes(b'synthetic test bytes, not an ONNX model')
        self.fixture = self.model_dir / 'offline_fixture.txt'
        self.reference = self.model_dir / 'offline_arm.txt'
        self.actual = self.repo / 'actual.txt'
        self.inp = np.zeros((4, 177))
        self.inp[[0, 2], 0] = 1
        self.out = np.zeros((4, 679))
        self.out[:, 0] = np.arange(4)
        self.out[:, 1] = self.inp[:, 0]
        self.out[:, 2] = 1
        self.out[:, 515:643:4] = 1
        self.out[:, 667:679] = np.tile([0., -.65, 1.3], 4)
        np.savetxt(self.fixture, self.inp)
        np.savetxt(self.reference, self.out)
        np.savetxt(self.actual, self.out)
        self.manifest = self.model_dir / 'offline.sha256'
        self.manifest.write_text(''.join(
            f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(self.repo)}\n'
            for p in (self.model, self.fixture)), encoding='utf-8')
        self.binary = self.repo / 'dreamer_offline_check'
        self.binary.write_text(
            '#!/usr/bin/env python3\nimport pathlib, sys\n'
            'sys.stdout.write(pathlib.Path(sys.argv[2]).with_name("offline_arm.txt").read_text())\n',
            encoding='utf-8')
        self.binary.chmod(0o700)

    def compare(self):
        with contextlib.redirect_stdout(io.StringIO()):
            compare(self.fixture, self.reference, self.actual)

    def test_valid_comparison(self):
        self.compare()

    def test_generate_has_expected_shape_and_resets(self):
        path = self.repo / 'generated.txt'
        with contextlib.redirect_stdout(io.StringIO()):
            generate(path, 8)
        data = np.loadtxt(path)
        self.assertEqual(data.shape, (8, 177))
        self.assertEqual(np.flatnonzero(data[:, 0]).tolist(), [0, 4])

    def test_missing_initial_reset(self):
        self.inp[0, 0] = 0
        np.savetxt(self.fixture, self.inp)
        self.out[:, 1] = self.inp[:, 0]
        np.savetxt(self.reference, self.out)
        np.savetxt(self.actual, self.out)
        with self.assertRaisesRegex(ValueError, 'reset sequence'):
            self.compare()

    def test_invalid_reset_flag(self):
        self.inp[1, 0] = 2
        np.savetxt(self.fixture, self.inp)
        with self.assertRaisesRegex(ValueError, 'reset sequence'):
            self.compare()

    def test_nonfinite_data(self):
        self.out[0, 3] = np.nan
        np.savetxt(self.actual, self.out)
        with self.assertRaisesRegex(ValueError, 'Nonfinite'):
            self.compare()

    def test_invalid_categorical_state(self):
        self.out[0, 516] = 1
        np.savetxt(self.actual, self.out)
        with self.assertRaisesRegex(ValueError, 'categorical state'):
            self.compare()

    def test_invalid_clipped_action(self):
        self.out[0, 655] = .5
        np.savetxt(self.actual, self.out)
        with self.assertRaisesRegex(ValueError, 'clipped action'):
            self.compare()

    def test_invalid_joint_target(self):
        self.out[0, 667] = .1
        np.savetxt(self.actual, self.out)
        with self.assertRaisesRegex(ValueError, 'joint target'):
            self.compare()

    def test_parity_drift(self):
        self.out[0, 3] = .01
        np.savetxt(self.actual, self.out)
        with self.assertRaisesRegex(SystemExit, 'FAIL: native inference parity'):
            self.compare()

    def test_checksum_rejects_modified_model(self):
        self.model.write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError, 'SHA256 mismatch'):
            verify_checksums(self.repo)

    def test_checksum_rejects_incomplete_manifest(self):
        self.manifest.write_text(self.manifest.read_text().splitlines()[0] + '\n')
        with self.assertRaisesRegex(ValueError, 'Incomplete checksum manifest'):
            verify_checksums(self.repo)

    def test_verify_runs_and_preserves_existing_output(self):
        target = self.repo / 'new.txt'
        with contextlib.redirect_stdout(io.StringIO()):
            verify(self.repo, self.binary, target)
            self.assertEqual(target.read_bytes(), self.reference.read_bytes())
            with self.assertRaises(FileExistsError):
                verify(self.repo, self.binary, target)
        self.assertEqual(target.read_bytes(), self.reference.read_bytes())

    def test_verify_propagates_native_failure(self):
        self.binary.write_text('#!/usr/bin/env python3\nimport sys\nsys.exit(7)\n')
        with contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaises(subprocess.CalledProcessError) as error:
                verify(self.repo, self.binary, self.repo / 'failed.txt')
        self.assertEqual(error.exception.returncode, 7)

    def test_verify_refuses_wrong_binary_name(self):
        with self.assertRaisesRegex(ValueError, 'Only the native offline checker'):
            verify(self.repo, self.repo / 'dreamer_deploy', self.repo / 'new.txt')


if __name__ == '__main__':
    unittest.main()
