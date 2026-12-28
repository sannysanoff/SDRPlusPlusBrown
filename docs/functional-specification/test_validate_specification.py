import html
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

import validate_specification as validator


class MarkupTests(unittest.TestCase):
    def test_visible_text_decodes_entities_once(self):
        self.assertEqual(validator.visible('<p>A &amp;amp; B</p>'), 'A &amp; B')
        self.assertEqual(validator.norm('A &amp;amp; B'), 'A &amp;amp; B')

    def test_balanced_markup_passes(self):
        self.assertEqual(validator.markup_errors('<div><p>ok</p></div>'), [])

    def test_unbalanced_markup_fails_closed(self):
        self.assertTrue(validator.markup_errors('<div><p>bad</div>'))

    def test_commented_feature_markup_is_rejected(self):
        document = '<!-- <section class="feature" id="feature-000"><p>hidden</p></section> -->'
        self.assertTrue(any('commented-out' in error for error in validator.markup_errors(document)))

    def test_internal_anchors_are_self_contained(self):
        self.assertEqual(validator.self_containment_errors('<a href="#ok">ok</a>'), [])

    def test_external_references_are_rejected(self):
        document = '<script src="app.js"></script><a href="other.html">other</a><style>@import "x";</style>'
        self.assertTrue(validator.self_containment_errors(document))

    def test_single_quoted_external_reference_is_rejected(self):
        self.assertTrue(validator.self_containment_errors("<a href='other.html'>other</a>"))

    def test_duplicate_attributes_cannot_hide_external_reference(self):
        document = "<a href='https://example.invalid/' href='#local'>local</a>"
        self.assertTrue(validator.self_containment_errors(document))
        self.assertTrue(any('duplicate attributes' in error for error in validator.markup_errors(document)))

    def test_css_dependencies_are_case_insensitive(self):
        for document in ['<style>@IMPORT "x";</style>', '<style>URL("x")</style>']:
            with self.subTest(document=document):
                self.assertTrue(validator.self_containment_errors(document))


class SanitationTests(unittest.TestCase):
    def test_source_and_condition_traceability_is_detected(self):
        text = 'core/src/gui/menus/source.cpp\n52 · if: offsetId\n--server'
        hits = validator.sanitation_hits(text)
        self.assertTrue({'source_path', 'source_file', 'condition_row', 'cli_flag'} <= set(hits))

    def test_user_level_protocol_wording_is_allowed(self):
        self.assertEqual(validator.sanitation_hits('HTTP diagnostics and WebSocket audio'), {})


class ConversionTests(unittest.TestCase):
    def test_html_and_plain_feature_bodies_match(self):
        document = '<section class="feature" id="feature-000" data-feature-index="0"><h3>000 — Demo</h3><h4>Open</h4><p>Start &amp; stop</p></section>'
        plain = 'FEATURE 000 — Demo\nOpen\nStart & stop'
        bodies = validator.plain_feature_bodies(plain, [0])
        self.assertEqual(validator.norm(validator.html_feature_body(document, 0, 'Demo')), validator.norm(bodies[0]))

    def test_double_decoding_cannot_hide_a_plain_text_mismatch(self):
        document = '<section class="feature" id="feature-000"><h3>000 — Demo</h3><p>A &amp;amp; B</p></section>'
        left = validator.norm(validator.html_feature_body(document, 0, 'Demo'))
        self.assertEqual(left, 'A &amp; B')
        self.assertNotEqual(left, validator.norm('A & B'))

    def test_literal_entity_text_matches_after_one_html_decode(self):
        document = '<section class="feature" id="feature-000"><h3>000 — Demo</h3><p>A &amp;amp; B</p></section>'
        plain = 'FEATURE 000 — Demo\nA &amp; B'
        bodies = validator.plain_feature_bodies(plain, [0])
        self.assertEqual(validator.norm(validator.html_feature_body(document, 0, 'Demo')), validator.norm(bodies[0]))

    def test_empty_html_feature_body_is_rejected(self):
        document = '<section class="feature" id="feature-000"><h3>000 — Demo</h3></section>'
        with self.assertRaises(ValueError):
            validator.html_feature_body(document, 0, 'Demo')

    def test_feature_heading_must_match_exactly(self):
        document = '<section class="feature" id="feature-000"><h3>000 — Demo extended</h3><p>body</p></section>'
        with self.assertRaises(ValueError):
            validator.html_feature_body(document, 0, 'Demo')

    def test_reordered_attributes_and_single_quotes_are_supported(self):
        document = "<section id='feature-000' class='feature'><h3>000 — Demo</h3><p>body</p></section>"
        self.assertEqual(validator.html_feature_body(document, 0, 'Demo'), 'body')

    def test_empty_plain_feature_body_is_rejected(self):
        with self.assertRaises(ValueError):
            validator.plain_feature_bodies('FEATURE 000 — Demo', [0])

    def test_plain_feature_heading_mismatch_is_rejected(self):
        with self.assertRaises(ValueError):
            validator.plain_feature_bodies('FEATURE 001 — Demo\nbody', [0])


class MetricTests(unittest.TestCase):
    def test_numeric_delta_has_sign_and_grouping(self):
        self.assertEqual(validator.delta(1000, 1003), '+3')
        self.assertEqual(validator.delta('before', 3), 'n/a')

    def test_missing_metric_is_na(self):
        self.assertEqual(validator.metric(None), 'n/a')
        self.assertEqual(validator.metric(1000), '1,000')


class SourceGenerator:
    def build_document(self, sections):
        parts = []
        for index, (name, body, _) in sorted(sections.items()):
            heading = html.escape(f'{index:03d} — {name}')
            content = ''.join('<p>' + html.escape(line) + '</p>' for line in body)
            parts.append(f'<section class="feature" id="feature-{index:03d}"><h3>{heading}</h3>{content}</section>')
        return ''.join(parts)

    def plain_document(self, sections):
        return ''.join(f'FEATURE {index:03d} — {name}\n' + '\n'.join(body) + '\n\n' for index, (name, body, _) in sorted(sections.items()))


class SourceComparisonTests(unittest.TestCase):
    def setUp(self):
        self.generator = SourceGenerator()
        self.source = {0: ('Demo', ['Open & stop'], None)}

    def test_current_source_bodies_match_both_final_artifacts(self):
        document = self.generator.build_document(self.source)
        plain = self.generator.plain_document(self.source)
        self.assertEqual(validator.source_narrative_mismatches(self.generator, self.source, document, plain), [])

    def test_mutually_stale_final_artifacts_are_rejected(self):
        stale = {0: ('Demo', ['Stale body'], None)}
        mismatches = validator.source_narrative_mismatches(
            self.generator, self.source, self.generator.build_document(stale), self.generator.plain_document(stale)
        )
        self.assertEqual({item['artifact'] for item in mismatches}, {'HTML', 'plain text'})
        self.assertEqual({item['index'] for item in mismatches}, {0})

    def test_source_only_mutation_is_rejected(self):
        changed = {0: ('Demo', ['Changed source'], None)}
        mismatches = validator.source_narrative_mismatches(
            self.generator, changed, self.generator.build_document(self.source), self.generator.plain_document(self.source)
        )
        self.assertEqual({item['artifact'] for item in mismatches}, {'HTML', 'plain text'})

    def test_source_entities_are_decoded_exactly_once(self):
        source = {0: ('Demo', ['A &amp; B'], None)}
        mismatches = validator.source_narrative_mismatches(
            self.generator, source, self.generator.build_document(source), self.generator.plain_document(source)
        )
        self.assertEqual(mismatches, [])


class MainFlowTests(unittest.TestCase):
    repository = Path(__file__).resolve().parents[2]
    handoff = Path('/common-volume/sdrpp-functional-spec')

    @staticmethod
    def command(*args):
        return subprocess.run(args, check=True, capture_output=True, text=True).stdout.strip()

    @classmethod
    def git(cls, repo, *args):
        return cls.command('git', '-C', str(repo), *args)

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='spec-validator-', dir=str(self.repository.parent))
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.base = self.root / 'handoff'
        self.checkout = self.root / 'checkout'
        self.report = self.root / 'report.html'
        relatives = [
            'internal/features-analysis.json',
            'final/documentation/index.html',
            'final/documentation/specification.txt',
            'final/documentation/README.md',
            'final/user-facing-documentation.txt',
            'work/hierarchical/build_guide.py',
            'work/hierarchical/build-metrics.json',
            'work/archive/final-correction-rerun-pre/final/documentation/index.html',
            'work/archive/final-correction-rerun-pre/final/documentation/specification.txt',
        ]
        for relative in relatives:
            target = self.base / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(self.handoff / relative, target)
        for directory in ['deep', 'integration', 'narrative']:
            shutil.copytree(self.handoff / 'work/hierarchical' / directory, self.base / 'work/hierarchical' / directory)
        archive_integrations = self.handoff / 'work/archive/final-correction-rerun-pre/work/hierarchical/integration'
        if archive_integrations.exists():
            shutil.copytree(archive_integrations, self.base / 'work/archive/final-correction-rerun-pre/work/hierarchical/integration')
        generator = self.base / 'work/hierarchical/build_guide.py'
        generator.write_text(generator.read_text().replace("Path('/common-volume/sdrpp-functional-spec')", f'Path({str(self.base)!r})'))
        self.checkout.mkdir()
        self.command('git', 'init', '-b', 'master', str(self.checkout))
        self.git(self.checkout, 'config', 'user.name', 'Fixture')
        self.git(self.checkout, 'config', 'user.email', 'fixture@example.invalid')
        docs = self.checkout / 'docs/functional-specification'
        docs.mkdir(parents=True)
        for name in ['README.md', 'specification.txt']:
            source = self.repository / 'docs/functional-specification' / name
            (docs / name).write_text(source.read_text().replace(str(self.handoff), str(self.base)))
        for name in ['validate_specification.py', 'test_validate_specification.py']:
            shutil.copy2(self.repository / 'docs/functional-specification' / name, docs / name)
        (self.checkout / 'application.cpp').write_text('int fixture_base;\n')
        self.git(self.checkout, 'add', 'application.cpp', 'docs/functional-specification')
        self.git(self.checkout, 'commit', '-m', 'Fixture base')
        self.base_head = self.git(self.checkout, 'rev-parse', 'HEAD')
        self.git(self.checkout, 'checkout', '-b', 'documentation-branch')
        with (docs / 'README.md').open('a') as handle:
            handle.write('\nFixture branch documentation.\n')
        self.git(self.checkout, 'add', 'docs/functional-specification')
        self.git(self.checkout, 'commit', '-m', 'Fixture documentation branch')
        self.git(self.checkout, 'remote', 'add', 'origin', str(self.checkout))
        self.git(self.checkout, 'update-ref', 'refs/remotes/origin/master', self.base_head)

    def run_validator(self, *extra_args):
        return subprocess.run([
            sys.executable,
            str(self.repository / 'docs/functional-specification/validate_specification.py'),
            '--repo', str(self.checkout),
            '--base', str(self.base),
            '--branch', 'documentation-branch',
            '--report', str(self.report),
            '--merge-base', self.base_head,
            *extra_args,
        ], capture_output=True, text=True, timeout=90, env=dict(os.environ, PYTHONDONTWRITEBYTECODE='1'))

    def payload(self, result):
        self.assertTrue(result.stdout, result.stderr)
        return json.loads(result.stdout)

    def assert_failed_stage(self, result, stage, expected_error):
        payload = self.payload(result)
        self.assertEqual(result.returncode, 1, payload)
        statuses = {item['name']: item['status'] for item in payload['stages']}
        self.assertEqual(statuses.get(stage), 'FAIL', payload)
        errors = [item for item in payload['errors'] if item.get('stage') == stage]
        self.assertIn(expected_error, json.dumps(errors, ensure_ascii=False), payload)
        return payload

    def test_clean_main_flow_passes(self):
        result = self.run_validator()
        payload = self.payload(result)
        self.assertEqual(result.returncode, 0, payload)
        self.assertEqual(payload['status'], 'PASS')
        self.assertEqual(payload['errors'], [])
        self.assertEqual(payload['features'], 66)

    def test_main_rejects_stale_source_body(self):
        path = self.base / 'work/hierarchical/deep/deep-01.txt'
        path.write_text(path.read_text().replace('A receiving session begins', 'A stale receiving session begins', 1))
        payload = self.assert_failed_stage(self.run_validator(), 'source_artifacts', 'final artifacts differ from generator source')
        mismatches = json.dumps(payload['errors'], ensure_ascii=False)
        self.assertIn('HTML', mismatches)
        self.assertIn('plain text', mismatches)

    def test_main_rejects_commented_feature(self):
        path = self.base / 'final/documentation/index.html'
        document = path.read_text()
        match = re.search(r'<section class="feature" id="feature-000".*?</section>', document, re.S)
        if match is None:
            self.fail('feature section not found')
        path.write_text(document[:match.start()] + '<!-- ' + match.group(0) + ' -->' + document[match.end():])
        payload = self.assert_failed_stage(self.run_validator(), 'html_structure', 'feature section coverage mismatch')
        self.assertIn('commented-out', json.dumps(payload['errors'], ensure_ascii=False))

    def test_main_rejects_double_entity_decoding(self):
        source = self.base / 'work/hierarchical/deep/deep-01.txt'
        source.write_text(source.read_text().replace('Opening, start, and stop', 'Opening &amp; start, and stop', 1))
        html_path = self.base / 'final/documentation/index.html'
        html_path.write_text(html_path.read_text().replace('Opening, start, and stop', 'Opening &amp;amp; start, and stop', 1))
        for name in ['specification.txt', '../user-facing-documentation.txt']:
            path = self.base / 'final/documentation' / name
            path.write_text(path.read_text().replace('Opening, start, and stop', 'Opening &amp;amp; start, and stop', 1))
        payload = self.assert_failed_stage(self.run_validator(), 'source_artifacts', 'final artifacts differ from generator source')
        self.assertIn('plain text', json.dumps(payload['errors'], ensure_ascii=False))

    def test_main_rejects_empty_feature_body(self):
        path = self.base / 'final/documentation/index.html'
        document = path.read_text()
        match = re.search(r'<section class="feature" id="feature-000".*?</section>', document, re.S)
        if match is None:
            self.fail('feature section not found')
        section = match.group(0)
        heading_match = re.search(r'<h3>.*?</h3>', section, re.S)
        if heading_match is None:
            self.fail('feature heading not found')
        heading = heading_match.group(0)
        opening = section[:section.index('>') + 1]
        path.write_text(document[:match.start()] + opening + heading + '</section>' + document[match.end():])
        self.assert_failed_stage(self.run_validator(), 'html_structure', 'empty or inconsistent HTML feature body')

    def test_main_rejects_single_quoted_external_link(self):
        path = self.base / 'final/documentation/index.html'
        path.write_text(path.read_text().replace('href="#chapter-000"', "href='other.html'", 1))
        payload = self.assert_failed_stage(self.run_validator(), 'html_structure', 'HTML is not self-contained')
        self.assertIn('non-anchor href', json.dumps(payload['errors'], ensure_ascii=False))

    def test_uncommitted_documentation_is_reported_and_rejected(self):
        with (self.checkout / 'docs/functional-specification/README.md').open('a') as handle:
            handle.write('\nUncommitted fixture documentation.\n')
        payload = self.assert_failed_stage(self.run_validator(), 'repository_scope', 'working tree is not clean')
        self.assertIn('docs/functional-specification/README.md', payload['repository_scope']['changed'])

    def test_scope_uses_reviewed_merge_base_not_updated_master(self):
        self.git(self.checkout, 'checkout', 'master')
        (self.checkout / 'master-only.txt').write_text('independent master commit\n')
        self.git(self.checkout, 'add', 'master-only.txt')
        self.git(self.checkout, 'commit', '-m', 'Independent master commit')
        master_head = self.git(self.checkout, 'rev-parse', 'HEAD')
        self.git(self.checkout, 'checkout', 'documentation-branch')
        self.git(self.checkout, 'update-ref', 'refs/remotes/origin/master', master_head)
        result = self.run_validator()
        payload = self.payload(result)
        self.assertEqual(result.returncode, 0, payload)
        self.assertNotIn('master-only.txt', payload['repository_scope']['changed'])
        self.assertEqual(payload['repository_scope']['merge_base'], self.base_head)

    def test_missing_base_metric_is_na_and_fails_closed(self):
        path = self.base / 'work/hierarchical/build-metrics.json'
        metrics = json.loads(path.read_text())
        del metrics['plain_text_bytes']
        path.write_text(json.dumps(metrics))
        self.assert_failed_stage(self.run_validator(), 'artifacts', 'generator metrics are unavailable')
        self.assertIn('<td>plain_text_bytes</td><td>n/a</td>', self.report.read_text())

    def test_report_directory_failure_is_controlled(self):
        self.report.mkdir()
        payload = self.assert_failed_stage(self.run_validator(), 'report', 'requested report write failed')
        fallback = Path(payload['report'])
        self.assertTrue(fallback.is_file())
        self.assertIn('<h1>FAIL</h1>', fallback.read_text())

    def test_log_directory_failure_is_controlled(self):
        log_path = self.base / 'work/hierarchical/validation-log.jsonl'
        log_path.mkdir()
        payload = self.assert_failed_stage(self.run_validator(), 'log', 'validation log could not be finalized')
        self.assertIn('log', json.dumps(payload['errors']))
        self.assertTrue(self.report.is_file())

    def test_unit_results_are_validated_and_included(self):
        before = self.root / 'unit-before.json'
        after = self.root / 'unit-after.json'
        before.write_text(json.dumps({
            'status': 'PASS', 'errors': [], 'testsRun': 1,
            'counts': {'PASS': 1, 'FAIL': 0, 'ERROR': 0, 'SKIP': 0},
            'tests': [{'name': 'before case', 'status': 'PASS', 'duration_seconds': 0.1}],
        }))
        after.write_text(json.dumps({
            'status': 'PASS', 'errors': [], 'testsRun': 2,
            'counts': {'PASS': 2, 'FAIL': 0, 'ERROR': 0, 'SKIP': 0},
            'tests': [
                {'name': 'before case', 'status': 'PASS', 'duration_seconds': 0.1},
                {'name': 'after case', 'status': 'PASS', 'duration_seconds': 0.2},
            ],
        }))
        result = self.run_validator('--unit-results', str(after), '--unit-results-before', str(before))
        payload = self.payload(result)
        self.assertEqual(result.returncode, 0, payload)
        report = self.report.read_text()
        self.assertIn('after case', report)
        self.assertIn('<td>Unit tests</td><td>1</td><td>2</td><td>+1</td>', report)

    def test_unit_results_reject_invalid_status(self):
        path = self.root / 'unit-invalid.json'
        path.write_text(json.dumps({
            'status': 'PASS', 'errors': [], 'testsRun': 1,
            'counts': {'PASS': 0, 'FAIL': 1, 'ERROR': 0, 'SKIP': 0},
            'tests': [{'name': 'invalid case', 'status': 'FAIL'}],
        }))
        self.assert_failed_stage(self.run_validator('--unit-results', str(path)), 'unit_tests', 'unit tests or directed fixtures did not pass')


if __name__ == '__main__':
    unittest.main()
