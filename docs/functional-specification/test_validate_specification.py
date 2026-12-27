import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock
import validate_specification as validator


class ConditionMaskingTests(unittest.TestCase):
    def test_line_comment_masking_preserves_literals_and_following_lines(self):
        source = 'if (c == "// literal") {\n  // remove this comment\n  next();\n}'
        changed = source.replace('next();', 'other();')
        masked = validator.mask_condition(source)
        self.assertIn('"// literal"', masked)
        self.assertIn('next();', masked)
        self.assertNotEqual(masked, validator.mask_condition(changed))

    def test_block_comment_masking_preserves_literals(self):
        source = 'const char *text = "/* keep */"; /* remove */\nnext();'
        masked = validator.mask_condition(source)
        self.assertIn('"/* keep */"', masked)
        self.assertIn('next();', masked)

    def test_raw_string_masking_preserves_content_and_whitespace(self):
        source = 'const char *text = R"tag(// keep  "quoted" /* keep */)tag"; // remove\nnext();'
        masked = validator.mask_condition(source)
        self.assertIn('// keep  "quoted" /* keep */', masked)
        self.assertIn('next();', masked)
        self.assertNotIn('// remove', masked)
        self.assertNotEqual(masked, validator.mask_condition(source.replace('// keep', '// changed')))

    def test_url_redaction_preserves_adjacent_code(self):
        source = 'call("https://one.example/a");first();'
        changed = 'call("https://one.example/a");second();'
        masked = validator.mask_condition(source)
        self.assertIn('first();', masked)
        self.assertNotEqual(masked, validator.mask_condition(changed))

    def test_unquoted_url_masking_preserves_suffix(self):
        first = validator.mask_source('Source https://one.example/a first')
        second = validator.mask_source('Source https://one.example/a second')
        self.assertIn('first', first)
        self.assertNotEqual(first, second)

    def test_uppercase_unquoted_url_is_not_masked_as_comment(self):
        first = validator.mask_source('Source HTTP://one.example/a first')
        changed = validator.mask_source('Source HTTP://one.example/a second')
        self.assertIn('first', first)
        self.assertNotEqual(first, changed)

    def test_uppercase_literal_url_redaction_matches_and_mismatches(self):
        first = 'call("HTTP://one.example/a");first();'
        same_url = 'call("HTTP://two.example/b");first();'
        changed_code = 'call("HTTP://one.example/a");second();'
        masked = validator.mask_condition(first)
        self.assertIn('[external URL redacted]', masked)
        self.assertNotIn('HTTP://one.example/a', masked)
        self.assertEqual(masked, validator.mask_condition(same_url))
        self.assertNotEqual(masked, validator.mask_condition(changed_code))


class ConcreteSampleTests(unittest.TestCase):
    def test_same_line_kinds_remain_distinct(self):
        validation = validator.Validation()
        conditions = [
            {'line': 398, 'kind': 'else', 'condition': 'else'},
            {'line': 398, 'kind': 'if', 'condition': "c == ' '"},
        ]
        rows = [
            ('398 · else: else', 'alternative/fallback branch'),
            ('398 · if: c == \' \'', 'entered/body or iteration'),
        ]
        validator.add_condition_samples(validation, 'example.cpp', conditions, rows)
        self.assertEqual(validation.status, 'PASS')
        self.assertEqual([sample['output'] for sample in validation.samples], ['398 · else: else', "398 · if: c == ' '"])
        self.assertTrue(all(sample['match'] for sample in validation.samples))

    def test_html_escaped_actual_sample_is_unescaped_for_report(self):
        validation = validator.Validation()
        conditions = [{'line': 398, 'kind': 'if', 'condition': "c == ' '"}]
        rows = [('398 · if: c == &#x27; &#x27;', 'entered/body or iteration')]
        validator.add_condition_samples(validation, 'example.cpp', conditions, rows)
        self.assertEqual(validation.status, 'PASS')
        self.assertEqual(validation.samples[0]['output'], "398 · if: c == ' '")

    def test_html_entity_decoding_is_not_applied_twice_to_comparison(self):
        validation = validator.Validation()
        conditions = [{'line': 398, 'kind': 'if', 'condition': 'value == "&"'}]
        rows = [('398 · if: value == &quot;&amp;amp;&quot;', 'entered/body or iteration')]
        validator.add_condition_samples(validation, 'example.cpp', conditions, rows)
        self.assertEqual(validation.status, 'FAIL')
        self.assertFalse(validation.samples[0]['match'])
        self.assertEqual(validation.samples[0]['output'], '398 · if: value == "&amp;"')

    def test_unquoted_nested_entity_mismatch_does_not_false_pass(self):
        validation = validator.Validation()
        conditions = [{'line': 398, 'kind': 'if', 'condition': 'a & b'}]
        rows = [('398 · if: a &amp;amp; b', 'entered/body or iteration')]
        validator.add_condition_samples(validation, 'example.cpp', conditions, rows)
        self.assertEqual(validation.status, 'FAIL')
        self.assertFalse(validation.samples[0]['match'])

    def test_identical_literal_entity_matches(self):
        validation = validator.Validation()
        conditions = [{'line': 398, 'kind': 'if', 'condition': 'value == "&amp;"'}]
        rows = [('398 · if: value == &quot;&amp;amp;&quot;', 'entered/body or iteration')]
        validator.add_condition_samples(validation, 'example.cpp', conditions, rows)
        self.assertEqual(validation.status, 'PASS')
        self.assertTrue(validation.samples[0]['match'])
        self.assertEqual(validation.samples[0]['output'], '398 · if: value == "&amp;"')

    def test_sample_mismatch_makes_overall_status_fail(self):
        validation = validator.Validation()
        conditions = [{'line': 398, 'kind': 'else', 'condition': 'else'}]
        rows = [('398 · if: c == \' \'', 'entered/body or iteration')]
        validator.add_condition_samples(validation, 'example.cpp', conditions, rows)
        self.assertEqual(validation.samples[0]['match'], False)
        self.assertEqual(validation.status, 'FAIL')
        self.assertEqual(validation.errors[0]['stage'], 'wspr_source')

    def test_literal_whitespace_is_preserved_for_actual_samples(self):
        cases = [
            ('quoted', 'value == "a  b"', 'value == "a b"'),
            ('raw', 'value == R"tag(a  b)tag"', 'value == R"tag(a b)tag"'),
        ]
        for label, doubled, single in cases:
            for description, expected, actual, status in [
                ('identical', doubled, doubled, 'PASS'),
                ('different', single, doubled, 'FAIL'),
            ]:
                with self.subTest(literal=label, comparison=description):
                    validation = validator.Validation()
                    conditions = [{'line': 398, 'kind': 'if', 'condition': expected}]
                    rows = [('398 · if: ' + actual, 'entered/body or iteration')]
                    validator.add_condition_samples(validation, 'example.cpp', conditions, rows)
                    self.assertEqual(validation.status, status)
                    self.assertEqual(validation.samples[0]['output'], '398 · if: ' + actual)


class RetryAccountingTests(unittest.TestCase):
    def test_retry_totals_use_only_exact_identity(self):
        identity = {'head': 'a' * 40, 'branch': 'feature/docs', 'pr': '130', 'report_path': '/report.html'}
        matching_validation = [dict(identity, status='FAIL'), dict(identity, status='PASS')]
        other_validation = [dict(identity, head='b' * 40), dict(identity, branch='other'), {'head': 'a' * 40, 'branch': 'feature/docs'}]
        generation_entries = [
            dict(identity, timestamp_utc='old-full'),
            {'head': 'a' * 40, 'pr': '130', 'timestamp_utc': 'old-legacy'},
            {'head': 'a' * 40, 'pr': '130', 'timestamp_utc': 'now'},
            {'head': 'b' * 40, 'pr': '130'},
            {'head': 'a' * 40, 'pr': '131'},
        ]
        current_generation = dict(identity, generated_utc='now')
        metrics = validator.retry_metrics(matching_validation + other_validation, generation_entries, **identity, current_generation=current_generation)
        self.assertEqual(metrics['attempts'], 3)
        self.assertEqual(metrics['retries'], 2)
        self.assertEqual(metrics['generation_attempts'], 2)
        self.assertEqual(metrics['generation_retries'], 1)
        self.assertEqual(metrics['excluded_validation_entries'], 3)
        self.assertEqual(metrics['excluded_generation_entries'], 3)
        self.assertEqual(metrics['historical_generation_entries'], 3)

    def test_incomplete_current_generation_identity_disables_generation_totals(self):
        identity = {'head': 'a' * 40, 'branch': 'feature/docs', 'pr': '130', 'report_path': '/report.html'}
        entry = dict(identity, timestamp_utc='now')
        incomplete = [
            None,
            {'head': 'a' * 40, 'pr': '130', 'report_path': '/report.html', 'generated_utc': 'now'},
            dict(identity),
        ]
        for current_generation in incomplete:
            with self.subTest(current_generation=current_generation):
                metrics = validator.retry_metrics([], [entry], **identity, current_generation=current_generation)
                self.assertIsNone(metrics['generation_attempts'])
                self.assertIsNone(metrics['generation_retries'])
                self.assertTrue(metrics['generation_identity_error'])
                self.assertEqual(metrics['excluded_generation_entries'], 1)
                self.assertEqual(metrics['excluded_validation_entries'], 0)

    def test_generation_log_merge_preserves_timestampless_entries(self):
        entries = [
            {'duration_seconds': 1.25, 'head': 'a' * 40, 'pr': '130', 'status': 'first'},
            {'duration_seconds': 1.25, 'head': 'a' * 40, 'pr': '130', 'status': 'second'},
        ]
        merged = validator.merge_generation_entries(entries)
        self.assertEqual(merged, entries)

    def test_generation_log_merge_requires_full_identity_for_deduplication(self):
        identity = {'head': 'a' * 40, 'branch': 'feature/docs', 'pr': '130', 'report_path': '/report.html'}
        legacy = [dict(identity, timestamp_utc='old', status='legacy')]
        canonical = [
            dict(identity, timestamp_utc='old', branch='other', status='other branch'),
            dict(identity, timestamp_utc='old', report_path='/other.html', status='other report'),
            dict(identity, timestamp_utc='old', status='canonical'),
        ]
        merged = validator.merge_generation_entries(legacy, canonical)
        self.assertEqual(len(merged), 3)
        self.assertEqual(
            {item['status'] for item in merged},
            {'canonical', 'other branch', 'other report'},
        )

    def test_generation_log_merge_preserves_conflicting_partial_identity(self):
        identity = {'head': 'a' * 40, 'branch': 'feature/docs', 'pr': '130', 'report_path': '/report.html'}
        legacy = [{'timestamp_utc': 'now', 'head': identity['head'], 'pr': '130', 'branch': 'other', 'status': 'legacy'}]
        canonical = [dict(identity, timestamp_utc='now', status='canonical')]
        merged = validator.merge_generation_entries(legacy, canonical)
        self.assertEqual(len(merged), 2)
        self.assertEqual({item['branch'] for item in merged}, {'other', 'feature/docs'})
        retry = validator.retry_metrics(
            [], merged, **identity,
            current_generation=dict(identity, generated_utc='now'),
        )
        self.assertEqual(retry['generation_attempts'], 1)
        self.assertEqual(retry['excluded_generation_entries'], 1)
        self.assertEqual(retry['historical_generation_entries'], 1)

    def test_generation_log_merge_dedupes_current_attempt(self):
        identity = {'head': 'a' * 40, 'branch': 'feature/docs', 'pr': '130', 'report_path': '/report.html'}
        legacy = [dict(identity, timestamp_utc='old', status='legacy')]
        canonical = [dict(identity, timestamp_utc='old', status='canonical'), dict(identity, timestamp_utc='new', status='new')]
        merged = validator.merge_generation_entries(legacy, canonical)
        self.assertEqual(len(merged), 2)
        self.assertEqual(next(item for item in merged if item['timestamp_utc'] == 'old')['status'], 'canonical')

    def test_generation_log_merge_prefers_canonical_legacy_counterpart(self):
        identity = {'head': 'a' * 40, 'branch': 'feature/docs', 'pr': '130', 'report_path': '/report.html'}
        legacy = [{'timestamp_utc': 'now', 'head': identity['head'], 'pr': '130', 'status': 'legacy'}]
        canonical = [dict(identity, timestamp_utc='now', status='canonical')]
        merged = validator.merge_generation_entries(legacy, canonical)
        retry = validator.retry_metrics(
            [], merged, **identity,
            current_generation=dict(identity, generated_utc='now'),
        )
        self.assertEqual(retry['generation_attempts'], 1)
        self.assertEqual(retry['generation_retries'], 0)
        self.assertEqual(len(merged), 1)
        self.assertEqual(merged[0]['status'], 'canonical')


class ProvenanceTests(unittest.TestCase):
    def test_offline_provenance_allows_marker_or_no_remote_claim(self):
        self.assertIsNone(validator.provenance_error('PR #130', 130, '', True))
        self.assertIsNone(validator.provenance_error('PR #130 remote read-back: not checked in offline mode', 130, '', True))

    def test_offline_provenance_rejects_a_remote_claim(self):
        remote = 'a' * 40
        for label in ['remote read-back', 'Remote_Read_Back', 'remote read-backed']:
            with self.subTest(label=label):
                self.assertIsNotNone(validator.provenance_error('PR #130 ' + label + ': ' + remote, 130, '', True))

    def test_offline_provenance_rejects_html_wrapped_malformed_labels(self):
        remote = 'a' * 40
        for label in ['Remote_Read_Back', 'remote read-backed']:
            for wrapper in ['<b>', '<b><!--x-->', '<b>\n<!--x-->\n']:
                with self.subTest(label=label, wrapper=wrapper):
                    text = 'PR #130 ' + wrapper + label + ': ' + remote + '</b>'
                    self.assertIsNotNone(validator.provenance_error(text, 130, '', True))

    def test_online_provenance_requires_the_remote_tip(self):
        self.assertIsNone(validator.provenance_error('PR #130 remote read-back: ' + 'a' * 40, 130, 'a' * 40, False))
        self.assertIsNotNone(validator.provenance_error('PR #130', 130, 'a' * 40, False))

    def test_provenance_claims_are_bound_to_pr_and_remote_claim(self):
        self.assertIsNotNone(validator.provenance_error('PR #1300 remote read-back: ' + 'a' * 40, 130, 'a' * 40, False))
        self.assertIsNotNone(validator.provenance_error('Source basis: ' + 'a' * 40 + '; PR #130', 130, 'a' * 40, False))
        self.assertIsNotNone(validator.provenance_error('PR #130 remote read-back: ' + 'b' * 40, 130, 'a' * 40, False))

    def test_wrapped_and_malformed_provenance_claims_are_fail_closed(self):
        wrapped = 'PR #130 <code>remote read-back:</code> <code>' + 'a' * 40 + '</code>'
        self.assertIsNone(validator.provenance_error(wrapped, 130, 'a' * 40, False))
        self.assertIsNotNone(validator.provenance_error(wrapped, 130, 'a' * 40, True))
        self.assertIsNotNone(validator.provenance_error(wrapped + ' remote read-back: ' + 'b' * 40, 130, 'a' * 40, False))

    def test_provenance_label_variants_and_hash_boundary(self):
        remote = 'a' * 40
        self.assertIsNone(validator.provenance_error('PR #130 Remote read-back: ' + remote, 130, remote, False))
        for label in ['Remote read-back', 'remote read back', 'remote readback', 'RemoteReadBack', 'Remote-ReadBack', 'RemoteRead-Back', 'remote-read-back']:
            with self.subTest(label=label):
                self.assertIsNotNone(validator.provenance_error('PR #130 ' + label + ': ' + remote, 130, remote, True))
                self.assertIsNone(validator.provenance_error('PR #130 ' + label + ': ' + remote, 130, remote, False))
        self.assertIsNotNone(validator.provenance_error('PR #130 remote read-back: ' + remote + 'g', 130, remote, False))
        self.assertIsNotNone(validator.provenance_error('PR #130 remote read-back: ' + remote + 'a', 130, remote, False))

    def test_provenance_claim_rejects_suffix_junk_after_optional_tags(self):
        remote = 'a' * 40
        wrapped_hash = 'PR #130 <code>remote read-back:</code> <code>' + remote + '</code>'
        wrapped_offline = 'PR #130 <code>remote read-back:</code> <code>not checked in offline mode</code>'
        cases = [
            ('PR #130 remote read-back: ' + remote + '-junk', remote, False),
            ('PR #130 remote read-back: ' + remote + ' -junk', remote, False),
            ('PR #130 remote read-back: ' + remote + ' junk', remote, False),
            ('PR #130 remote read-back: ' + remote + '.-junk', remote, False),
            ('PR #130 remote read-back: ' + remote + '..junk', remote, False),
            ('PR #130 remote read-back: ' + remote + '...</code>junk', remote, False),
            (wrapped_hash + '-junk', remote, False),
            (wrapped_hash + ' -junk', remote, False),
            (wrapped_hash + '.-junk', remote, False),
            (wrapped_hash + '.</code>junk', remote, False),
            (wrapped_hash + '</code><junk>junk', remote, False),
            ('PR #130 remote read-back: not checked in offline mode-junk', '', True),
            ('PR #130 remote read-back: not checked in offline mode -junk', '', True),
            ('PR #130 remote read-back: not checked in offline mode.-junk', '', True),
            (wrapped_offline + '-junk', '', True),
            (wrapped_offline + ' -junk', '', True),
        ]
        for text, remote_value, offline in cases:
            with self.subTest(text=text):
                self.assertIsNotNone(validator.provenance_error(text, 130, remote_value, offline))

    def test_provenance_claim_allows_whitespace_tags_and_sentence_punctuation(self):
        remote = 'a' * 40
        wrapped = 'PR #130 <code>remote read-back:</code> <code>' + remote + '</code>'
        for suffix in ['', ' ', '.', ';', ',', '!', '?', '. Next paragraph']:
            with self.subTest(suffix=suffix):
                self.assertIsNone(validator.provenance_error('PR #130 remote read-back: ' + remote + suffix, 130, remote, False))
        for suffix in ['', ' ', '.', ';']:
            with self.subTest(wrapped_suffix=suffix):
                self.assertIsNone(validator.provenance_error(wrapped + suffix, 130, remote, False))
        offline = 'PR #130 remote read-back: not checked in offline mode</code>.'
        self.assertIsNone(validator.provenance_error(offline, 130, '', True))


class BlobProvenanceTests(unittest.TestCase):
    def test_dirty_working_tree_does_not_inherit_head_blob_identity(self):
        dirty = validator.blob_provenance('a' * 40, 'docs/example.md', 'blob-id', False)
        self.assertEqual(dirty['revision'], 'unavailable — working tree differs')
        self.assertEqual(dirty['git_blob'], 'n/a')
        clean = validator.blob_provenance('a' * 40, 'docs/example.md', 'blob-id', True)
        self.assertEqual(clean['revision'], 'a' * 40 + ':docs/example.md')
        self.assertEqual(clean['git_blob'], 'blob-id')

    def test_committed_blob_uses_explicit_head_not_current_checkout(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory)
            subprocess.run(['git', 'init', '-q', str(repo)], check=True)
            (repo / 'docs').mkdir()
            path = repo / 'docs/example.md'
            path.write_text('old')
            subprocess.run(['git', '-C', str(repo), 'add', 'docs/example.md'], check=True)
            subprocess.run(['git', '-C', str(repo), '-c', 'user.name=Test', '-c', 'user.email=test@example.invalid', 'commit', '-qm', 'old'], check=True)
            old_head = subprocess.check_output(['git', '-C', str(repo), 'rev-parse', 'HEAD'], text=True).strip()
            old_blob = subprocess.check_output(['git', '-C', str(repo), 'rev-parse', 'HEAD:docs/example.md'], text=True).strip()
            path.write_text('new')
            subprocess.run(['git', '-C', str(repo), 'add', 'docs/example.md'], check=True)
            subprocess.run(['git', '-C', str(repo), '-c', 'user.name=Test', '-c', 'user.email=test@example.invalid', 'commit', '-qm', 'new'], check=True)
            committed, local, provenance = validator.committed_document_blob(repo, 'docs/example.md', old_head)
            self.assertEqual(committed, b'old')
            self.assertEqual(local, b'new')
            self.assertEqual(provenance['head'], old_head)
            self.assertEqual(provenance['git_blob'], old_blob)
            self.assertFalse(provenance['matches'])


class FinalizationTests(unittest.TestCase):
    def test_late_errors_replace_prior_pass_in_run_and_validation(self):
        run = {'status': 'PASS', 'errors': []}
        validation = {'status': 'PASS', 'errors': [], 'wall_seconds': 1.0}
        errors = [{'stage': 'report_finalize', 'error': 'simulated'}]
        status = validator.finalize_run(run, validation, errors, {'outer_wall_seconds': 2.0})
        self.assertEqual(status, 'FAIL')
        self.assertEqual(run['status'], 'FAIL')
        self.assertEqual(validation['status'], 'FAIL')
        self.assertEqual(run['errors'], errors)
        self.assertEqual(validation['errors'], errors)
        self.assertNotIn('wall_seconds', validation)
        self.assertEqual(validation['outer_wall_seconds'], 2.0)

    def test_failed_report_stage_keeps_pre_report_wall_boundary(self):
        validation = validator.Validation()
        def fail(_):
            raise RuntimeError('simulated')
        with mock.patch.object(validator.time, 'monotonic', side_effect=[10.05, 10.10, 10.20]):
            inner_wall, stage = validator.report_stage_metrics(validation, 10.0, fail)
        self.assertEqual(inner_wall, 0.05)
        self.assertEqual(stage['duration_seconds'], 0.1)
        self.assertEqual(stage['status'], 'FAIL')
        self.assertEqual(validation.status, 'FAIL')

    def test_failure_report_is_self_contained_and_fail_closed(self):
        report = validator.failure_report([{'stage': 'report_finalize', 'error': 'simulated <failure>'}], {'outer_wall_seconds': 1.25})
        self.assertIn('<h1>FAIL</h1>', report)
        self.assertIn('simulated &lt;failure&gt;', report)
        self.assertIn('<style>', report)
        self.assertNotIn('PASS', report)
        self.assertNotIn('src="http', report)
        self.assertNotIn('href="http', report)
    def run_report_main(self, base, report, log_text=None, fail_current_validation=False, fail_current_validation_fallback=False, fail_metrics=False, fail_final_verification=False, fail_final_verification_fallback=False, fail_run_snapshot=False, seed_artifacts=False):
        work = base / 'work'
        work.mkdir(parents=True, exist_ok=True)
        (base / 'final' / 'documentation').mkdir(parents=True, exist_ok=True)
        repo = base / 'repo'
        repo.mkdir(parents=True, exist_ok=True)
        report.parent.mkdir(parents=True, exist_ok=True)
        if log_text is not None:
            (work / 'reviewer-correction-validation-log.jsonl').write_text(log_text)

        head = 'a' * 40
        identity_fields = {'head': head, 'branch': 'feature/docs', 'pr': '130', 'report_path': str(report)}
        identity = dict(identity_fields, remote_sha=head, pr={'state': 'OPEN', 'headRefOid': head})
        generation = dict(identity_fields, remote_sha=head, generated_utc='now', status='PASS', duration_seconds=0.1, artifacts=[])
        artifact = {
            'before': {},
            'size': 1000000,
            'sha256': 'final-html-sha256',
            'features': validator.EXPECTED_FEATURES,
            'inventory_rows': 858,
            'blocks': 68,
            'conditions': 3262,
            'provenance_rows': 3262,
            'blank_provenance': 0,
            'provenance_sample': None,
        }
        results = {
            'registers': None,
            'source_identity': {'files': 858, 'mismatches': 0},
            'git_and_pr': identity,
            'documents_and_provenance': None,
            'generation_provenance': generation,
            'final_html': artifact,
            'wspr_source': None,
            'artifact_metadata': None,
        }
        observed = {}
        real_stage = validator.Validation.stage

        def fake_stage(validation, name, function):
            observed['validation'] = validation
            if name == 'artifact_metadata' and seed_artifacts:
                for artifact_name in ['report-metrics.json', 'reviewer-correction-validation-log.jsonl']:
                    path = work / artifact_name
                    if path.exists():
                        validation.artifacts.append({'path': str(path), 'bytes': path.stat().st_size, 'sha256': validator.digest(path)})
            if name == 'report':
                return real_stage(validation, name, function)
            validation.stages.append({'name': name, 'duration_seconds': 0.0, 'status': 'PASS'})
            return results.get(name)

        argv = [
            'validate_specification.py', '--repo', str(repo), '--base', str(base),
            '--branch', 'feature/docs', '--compare-repo', 'owner/repository',
            '--pr', '130', '--ticket', 'T-123', '--report', str(report),
        ]
        real_write_text = Path.write_text

        def selective_write_text(path, data, *args, **kwargs):
            if fail_current_validation and path.name == 'current-validation.json':
                raise OSError('simulated current-validation persistence failure')
            if fail_current_validation_fallback and path.name == 'current-validation.json.recovery.tmp':
                raise OSError('simulated current-validation atomic fallback failure')
            if fail_metrics and path.name == 'report-metrics.json':
                raise OSError('simulated report-metrics persistence failure')
            if fail_final_verification and path.name == 'final-verification.json':
                raise OSError('simulated final-verification persistence failure')
            if fail_final_verification_fallback and path.name == 'final-verification.json.recovery.tmp':
                raise OSError('simulated final-verification atomic fallback failure')
            if fail_run_snapshot and path.name in {'final-verification-run.txt', 'final-verification-run.txt.recovery.tmp'}:
                raise OSError('simulated run snapshot persistence failure')
            return real_write_text(path, data, *args, **kwargs)

        with (
            mock.patch.object(validator.Validation, 'stage', new=fake_stage),
            mock.patch.object(validator, 'git', return_value=''),
            mock.patch.object(sys, 'argv', argv),
            mock.patch.object(Path, 'write_text', new=selective_write_text),
            mock.patch('builtins.print'),
        ):
            with self.assertRaises(SystemExit) as raised:
                validator.main()
        return raised.exception.code, observed['validation'], work

    def test_final_report_refreshes_snapshot_hashes_and_persists_artifacts(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            work = base / 'work'
            work.mkdir(parents=True)
            head = 'a' * 40
            stale_head = 'b' * 40
            for name in ['reviewer-correction-generation.json', 'final-fix-generation.json']:
                (work / name).write_text(json.dumps({'head': head, 'remote_sha': head, 'status': 'PASS'}))
            old_hashes = {}
            for name in ['current-validation.json', 'final-verification.json', 'validation-metrics.json']:
                path = work / name
                path.write_text(json.dumps({'head': stale_head, 'remote_sha': stale_head, 'status': 'PASS'}))
                old_hashes[name] = validator.digest(path)
            for name in ['final-verification-run.txt', 'final-git-status.txt', 'final-git-diff.txt']:
                path = work / name
                path.write_text('stale ' + name + '\n')
                old_hashes[name] = validator.digest(path)
            previous_run = {
                'status': 'PASS', 'head': head, 'branch': 'feature/docs',
                'pr': '130', 'report_path': str(report), 'errors': [],
            }
            exit_code, _, work = self.run_report_main(
                base, report, log_text=json.dumps(previous_run) + '\n',
            )
            self.assertEqual(exit_code, 0)

            report_text = report.read_text()
            self.assertIn(validator.digest(work / 'final-verification.json'), report_text)
            persisted = json.loads((work / 'current-validation.json').read_text())
            artifacts = {item['path']: item for item in persisted['artifacts']}
            self.assertNotIn(str(work / 'current-validation.json'), artifacts)
            expected_names = [
                'reviewer-correction-generation.json', 'final-fix-generation.json',
                'final-verification.json', 'validation-metrics.json',
                'final-verification-run.txt', 'final-git-status.txt', 'final-git-diff.txt',
            ]
            for name in expected_names:
                path = work / name
                self.assertIn(str(path), artifacts)
                self.assertEqual(artifacts[str(path)]['sha256'], validator.digest(path))
                self.assertIn(validator.digest(path), report_text)
            self.assertIn(validator.digest(work / 'current-validation.json'), report_text)
            for old_hash in old_hashes.values():
                self.assertNotIn(old_hash, report_text)

    def test_report_metrics_and_validation_log_hashes_are_refreshed(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            work = base / 'work'
            work.mkdir(parents=True)
            head = 'a' * 40
            previous_run = {
                'status': 'PASS', 'head': head, 'branch': 'feature/docs',
                'pr': '130', 'report_path': str(report), 'errors': [],
            }
            log_text = json.dumps(previous_run) + '\n'
            log_path = work / 'reviewer-correction-validation-log.jsonl'
            metrics_path = work / 'report-metrics.json'
            log_path.write_text(log_text)
            metrics_path.write_text('stale metrics\n')
            old_hashes = {log_path: validator.digest(log_path), metrics_path: validator.digest(metrics_path)}
            exit_code, _, work = self.run_report_main(
                base, report, log_text=log_text, seed_artifacts=True,
            )
            self.assertEqual(exit_code, 0)

            report_text = report.read_text()
            fresh_hashes = [validator.digest(log_path), validator.digest(metrics_path)]
            for fresh_hash in fresh_hashes:
                self.assertIn(fresh_hash, report_text)
            for old_hash in old_hashes.values():
                self.assertNotIn(old_hash, report_text)

            persisted = json.loads((work / 'current-validation.json').read_text())
            artifacts = {item['path']: item for item in persisted['artifacts']}
            self.assertNotIn(str(metrics_path), artifacts)
            self.assertEqual(artifacts[str(log_path)]['sha256'], validator.digest(log_path))

    def test_malformed_log_still_persists_final_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            work = base / 'work'
            work.mkdir(parents=True)
            head = 'a' * 40
            previous_run = {
                'status': 'PASS', 'head': head, 'branch': 'feature/docs',
                'pr': '130', 'report_path': str(report), 'errors': [],
            }
            (work / 'current-validation.json').write_text(json.dumps({'status': 'PASS', 'errors': []}))
            log_text = json.dumps(previous_run) + '\n{not-json}\n'
            exit_code, _, work = self.run_report_main(base, report, log_text=log_text)
            self.assertEqual(exit_code, 1)

            runs = []
            for line in (work / 'reviewer-correction-validation-log.jsonl').read_text().splitlines():
                try:
                    runs.append(json.loads(line))
                except json.JSONDecodeError:
                    pass
            self.assertTrue(runs)
            self.assertEqual(runs[-1]['status'], 'FAIL')
            persisted = json.loads((work / 'current-validation.json').read_text())
            self.assertEqual(persisted['status'], 'FAIL')
            self.assertTrue((work / 'final-verification-run.txt').read_text().startswith('FAIL'))

    def test_metrics_persistence_failure_leaves_final_fail_state(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            work = base / 'work'
            work.mkdir(parents=True)
            head = 'a' * 40
            previous_run = {
                'status': 'PASS', 'head': head, 'branch': 'feature/docs',
                'pr': '130', 'report_path': str(report), 'errors': [],
            }
            (work / 'current-validation.json').write_text(json.dumps({'status': 'PASS', 'errors': []}))
            exit_code, _, work = self.run_report_main(
                base, report, log_text=json.dumps(previous_run) + '\n', fail_metrics=True,
            )
            self.assertEqual(exit_code, 1)
            persisted = json.loads((work / 'current-validation.json').read_text())
            self.assertEqual(persisted['status'], 'FAIL')
            self.assertTrue((work / 'final-verification-run.txt').read_text().startswith('FAIL'))
            self.assertIn('<h1>FAIL</h1>', report.read_text())

    def test_final_verification_persistence_failure_recovers_fail_snapshot(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            work = base / 'work'
            work.mkdir(parents=True)
            head = 'a' * 40
            previous_run = {
                'status': 'PASS', 'head': head, 'branch': 'feature/docs',
                'pr': '130', 'report_path': str(report), 'errors': [],
            }
            (work / 'current-validation.json').write_text(json.dumps({'status': 'PASS', 'errors': []}))
            (work / 'final-verification.json').write_text(json.dumps({'status': 'PASS', 'head': head, 'errors': []}))
            (work / 'final-verification-run.txt').write_text('PASS stale snapshot\n')
            exit_code, _, work = self.run_report_main(
                base, report, log_text=json.dumps(previous_run) + '\n',
                fail_final_verification=True,
            )
            self.assertEqual(exit_code, 1)
            snapshot = json.loads((work / 'final-verification.json').read_text())
            self.assertEqual(snapshot['status'], 'FAIL')
            self.assertEqual(snapshot['head'], head)
            self.assertTrue((work / 'final-verification-run.txt').read_text().startswith('FAIL'))
            self.assertEqual(json.loads((work / 'current-validation.json').read_text())['status'], 'FAIL')

    def test_unrecoverable_snapshot_write_does_not_leave_stale_pass(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            work = base / 'work'
            work.mkdir(parents=True)
            head = 'a' * 40
            previous_run = {'status': 'PASS', 'head': head, 'branch': 'feature/docs', 'pr': '130', 'report_path': str(report), 'errors': []}
            (work / 'current-validation.json').write_text(json.dumps({'status': 'PASS', 'errors': []}))
            snapshot_path = work / 'final-verification.json'
            snapshot_path.write_text(json.dumps({'status': 'PASS', 'head': head, 'errors': []}))
            (work / 'final-verification-run.txt').write_text('PASS stale snapshot\n')
            exit_code, _, work = self.run_report_main(
                base, report, log_text=json.dumps(previous_run) + '\n',
                fail_final_verification=True, fail_final_verification_fallback=True,
            )
            self.assertEqual(exit_code, 1)
            if snapshot_path.exists(): self.assertEqual(json.loads(snapshot_path.read_text())['status'], 'FAIL')
            self.assertTrue((work / 'final-verification-run.txt').read_text().startswith('FAIL'))
            persisted = json.loads((work / 'current-validation.json').read_text())
            self.assertEqual(persisted['status'], 'FAIL')
            self.assertTrue(any(error['stage'] == 'report_finalize_snapshot' for error in persisted['errors']))

    def test_unrecoverable_run_snapshot_write_does_not_leave_stale_pass(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            work = base / 'work'
            work.mkdir(parents=True)
            head = 'a' * 40
            previous_run = {'status': 'PASS', 'head': head, 'branch': 'feature/docs', 'pr': '130', 'report_path': str(report), 'errors': []}
            (work / 'current-validation.json').write_text(json.dumps({'status': 'PASS', 'errors': []}))
            (work / 'final-verification.json').write_text(json.dumps({'status': 'PASS', 'head': head, 'errors': []}))
            run_path = work / 'final-verification-run.txt'
            run_path.write_text('PASS stale snapshot\n')
            exit_code, _, work = self.run_report_main(
                base, report, log_text=json.dumps(previous_run) + '\n', fail_run_snapshot=True,
            )
            self.assertEqual(exit_code, 1)
            self.assertEqual(json.loads((work / 'final-verification.json').read_text())['status'], 'FAIL')
            if run_path.exists(): self.assertTrue(run_path.read_text().startswith('FAIL'))
            persisted = json.loads((work / 'current-validation.json').read_text())
            self.assertEqual(persisted['status'], 'FAIL')
            self.assertTrue(any(error['stage'] == 'report_finalize_run_snapshot' for error in persisted['errors']))

    def test_unrecoverable_current_validation_write_does_not_leave_stale_pass(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            work = base / 'work'
            work.mkdir(parents=True)
            head = 'a' * 40
            previous_run = {'status': 'PASS', 'head': head, 'branch': 'feature/docs', 'pr': '130', 'report_path': str(report), 'errors': []}
            validation_path = work / 'current-validation.json'
            validation_path.write_text(json.dumps({'status': 'PASS', 'errors': []}))
            exit_code, _, work = self.run_report_main(
                base, report, log_text=json.dumps(previous_run) + '\n',
                fail_current_validation=True, fail_current_validation_fallback=True,
            )
            self.assertEqual(exit_code, 1)
            if validation_path.exists(): self.assertEqual(json.loads(validation_path.read_text())['status'], 'FAIL')
            runs = [json.loads(line) for line in (work / 'reviewer-correction-validation-log.jsonl').read_text().splitlines()]
            self.assertEqual(runs[-1]['status'], 'FAIL')
            self.assertIn('<h1>FAIL</h1>', report.read_text())

    def test_failure_persistence_error_still_writes_fallback_html(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            exit_code, _, work = self.run_report_main(
                base, report, log_text='{not-json}\n', fail_current_validation=True,
            )
            self.assertEqual(exit_code, 1)
            runs = []
            for line in (work / 'reviewer-correction-validation-log.jsonl').read_text().splitlines():
                try:
                    runs.append(json.loads(line))
                except json.JSONDecodeError:
                    pass
            self.assertTrue(runs)
            self.assertEqual(runs[-1]['status'], 'FAIL')
            report_text = report.read_text()
            self.assertIn('<h1>FAIL</h1>', report_text)
            self.assertIn('<style>', report_text)
            self.assertNotIn('src="http', report_text)
            self.assertNotIn('href="http', report_text)

    def test_finalization_write_failure_recovers_fail_state_with_atomic_fallback(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / 'base'
            report = base / 'report.html'
            work = base / 'work'
            work.mkdir(parents=True)
            head = 'a' * 40
            previous_run = {
                'status': 'PASS', 'head': head, 'branch': 'feature/docs',
                'pr': '130', 'report_path': str(report), 'errors': [],
            }
            (work / 'current-validation.json').write_text(json.dumps({'status': 'PASS', 'errors': []}))
            exit_code, _, work = self.run_report_main(
                base, report, log_text=json.dumps(previous_run) + '\n',
                fail_current_validation=True,
            )
            self.assertEqual(exit_code, 1)

            persisted = json.loads((work / 'current-validation.json').read_text())
            self.assertEqual(persisted['status'], 'FAIL')
            self.assertTrue(persisted['errors'])
            runs = [json.loads(line) for line in (work / 'reviewer-correction-validation-log.jsonl').read_text().splitlines()]
            self.assertEqual(runs[-1]['status'], 'FAIL')
            self.assertTrue(runs[-1]['errors'])
            report_text = report.read_text()
            self.assertIn('<h1>FAIL</h1>', report_text)
            self.assertIn('<style>', report_text)
            self.assertNotIn('<h1>PASS</h1>', report_text)
            self.assertNotIn('src="http', report_text)
            self.assertNotIn('href="http', report_text)


if __name__ == '__main__':
    unittest.main()
