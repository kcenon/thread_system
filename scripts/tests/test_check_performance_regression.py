import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS_DIR = Path(__file__).resolve().parents[1]
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import check_performance_regression as cpr


def _make_context(num_cpus=4, l1_size=32768, l3_size=33554432):
    return {
        'num_cpus': num_cpus,
        'caches': [
            {'type': 'Data', 'level': 1, 'size': l1_size},
            {'type': 'Unified', 'level': 3, 'size': l3_size},
        ],
    }


class CheckPerformanceRegressionTests(unittest.TestCase):
    def test_same_hardware_regression_and_improvement(self):
        ctx = _make_context()
        baseline = {
            'context': ctx,
            'benchmarks': [
                {'name': 'BM_Fast', 'cpu_time': 100.0},
                {'name': 'BM_Slow', 'cpu_time': 100.0},
                {'name': 'BM_Same', 'cpu_time': 100.0},
            ],
        }
        current = {
            'context': ctx,
            'benchmarks': [
                {'name': 'BM_Fast', 'cpu_time': 80.0},
                {'name': 'BM_Slow', 'cpu_time': 125.0},
                {'name': 'BM_Same', 'cpu_time': 102.0},
            ],
        }

        hw_ok, _ = cpr.contexts_compatible(current['context'], baseline['context'])
        self.assertTrue(hw_ok)

        regressions, improvements = cpr.check_regression(current, baseline, threshold=5.0)
        self.assertEqual([r['name'] for r in regressions], ['BM_Slow'])
        self.assertAlmostEqual(regressions[0]['change_pct'], 25.0)
        self.assertEqual([i['name'] for i in improvements], ['BM_Fast'])
        self.assertAlmostEqual(improvements[0]['change_pct'], -20.0)

    def test_aggregate_median_preferred_and_stddev_cv_ignored(self):
        baseline = {
            'context': _make_context(),
            'benchmarks': [
                {'name': 'BM_EmptyJobSubmission/1', 'cpu_time': 400.0},
                {'name': 'BM_JobThroughput/4/0', 'cpu_time': 1000.0},
            ],
        }
        current = {
            'context': _make_context(),
            'benchmarks': [
                {
                    'name': 'BM_EmptyJobSubmission/1_mean',
                    'run_name': 'BM_EmptyJobSubmission/1',
                    'aggregate_name': 'mean',
                    'cpu_time': 460.0,
                },
                {
                    'name': 'BM_EmptyJobSubmission/1_median',
                    'run_name': 'BM_EmptyJobSubmission/1',
                    'aggregate_name': 'median',
                    'cpu_time': 350.0,
                },
                {
                    'name': 'BM_EmptyJobSubmission/1_stddev',
                    'run_name': 'BM_EmptyJobSubmission/1',
                    'aggregate_name': 'stddev',
                    'cpu_time': 900.0,
                },
                {
                    'name': 'BM_EmptyJobSubmission/1_cv',
                    'run_name': 'BM_EmptyJobSubmission/1',
                    'aggregate_name': 'cv',
                    'cpu_time': 0.1,
                },
                {
                    'name': 'BM_JobThroughput/4/0_median',
                    'aggregate_name': 'median',
                    'cpu_time': 1200.0,
                },
            ],
        }

        regressions, improvements = cpr.check_regression(current, baseline, threshold=5.0)
        self.assertEqual([r['name'] for r in regressions], ['BM_JobThroughput/4/0'])
        self.assertEqual([i['name'] for i in improvements], ['BM_EmptyJobSubmission/1'])
        self.assertAlmostEqual(improvements[0]['current'], 350.0)

    def test_prefers_real_time_with_cpu_time_fallback(self):
        baseline = {
            'context': _make_context(),
            'benchmarks': [
                {'name': 'BM_ScalingEfficiency/4', 'real_time': 4000.0, 'cpu_time': 3900.0},
                {'name': 'BM_CpuOnly', 'cpu_time': 200.0},
            ],
        }
        current = {
            'context': _make_context(),
            'benchmarks': [
                {'name': 'BM_ScalingEfficiency/4', 'real_time': 4800.0, 'cpu_time': 80.0},
                {'name': 'BM_CpuOnly', 'cpu_time': 150.0},
            ],
        }

        regressions, improvements = cpr.check_regression(current, baseline, threshold=5.0)
        self.assertEqual([r['name'] for r in regressions], ['BM_ScalingEfficiency/4'])
        self.assertAlmostEqual(regressions[0]['change_pct'], 20.0)
        self.assertEqual([i['name'] for i in improvements], ['BM_CpuOnly'])
        self.assertAlmostEqual(improvements[0]['change_pct'], -25.0)

    def test_heterogeneous_hardware_is_informational_by_default(self):
        baseline = {
            'context': _make_context(num_cpus=4, l1_size=32768, l3_size=33554432),
            'benchmarks': [{'name': 'BM_ScalingEfficiency/1', 'cpu_time': 4400.0}],
        }
        current = {
            'context': _make_context(num_cpus=4, l1_size=49152, l3_size=503316480),
            'benchmarks': [{'name': 'BM_ScalingEfficiency/1_median', 'aggregate_name': 'median', 'cpu_time': 18000.0}],
        }

        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            base_path = tmp_dir / 'base.json'
            curr_path = tmp_dir / 'curr.json'
            out_path = tmp_dir / 'report.md'
            base_path.write_text(json.dumps(baseline), encoding='utf-8')
            curr_path.write_text(json.dumps(current), encoding='utf-8')

            proc_default = subprocess.run(
                [
                    sys.executable,
                    str(SCRIPTS_DIR / 'check_performance_regression.py'),
                    '--current',
                    str(curr_path),
                    '--baseline',
                    str(base_path),
                    '--threshold',
                    '5.0',
                    '--output',
                    str(out_path),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(proc_default.returncode, 0)
            report_text = out_path.read_text(encoding='utf-8')
            self.assertIn('Informational Comparison (Different Runner Hardware)', report_text)
            self.assertNotIn('🔴', report_text)

            proc_strict = subprocess.run(
                [
                    sys.executable,
                    str(SCRIPTS_DIR / 'check_performance_regression.py'),
                    '--current',
                    str(curr_path),
                    '--baseline',
                    str(base_path),
                    '--threshold',
                    '5.0',
                    '--output',
                    str(out_path),
                    '--strict-hardware',
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(proc_strict.returncode, 1)
            strict_report = out_path.read_text(encoding='utf-8')
            self.assertIn('Performance Regressions', strict_report)
            self.assertIn('BM_ScalingEfficiency/1', strict_report)


if __name__ == '__main__':
    unittest.main()
