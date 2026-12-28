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
        after_log = next(item for item in payload['stages'] if item['name'] == 'report_after_log')
        self.assertIn(f"<td>report_after_log timing</td><td>{after_log['duration_seconds']:.6f} s</td>", self.report.read_text())

    def test_retry_accounting_is_normalized_across_heads(self):
        head = self.git(self.checkout, 'rev-parse', 'HEAD')
        log_path = self.base / 'work/hierarchical/validation-log.jsonl'
        rows = [
            {'report_path': str(self.report), 'head': 'previous-head', 'attempt': 1, 'status': 'PASS'},
            {'report_path': str(self.report), 'head': head, 'attempt': 1, 'status': 'FAIL'},
            {'report_path': str(self.root / 'other-report.html'), 'head': head, 'attempt': 1, 'status': 'FAIL'},
        ]
        log_path.write_text('\n'.join(json.dumps(row) for row in rows) + '\n')
        result = self.run_validator()
        payload = self.payload(result)
        self.assertEqual(result.returncode, 0, payload)
        self.assertEqual(payload['attempts'], 3)
        self.assertEqual(payload['retries'], 1)
        self.assertEqual(payload['cross_head_attempts'], 1)
        report = self.report.read_text()
        self.assertIn('<td>Cross-HEAD attempts</td>', report)
        self.assertIn('<td>Attempts / retries</td><td>3 total for report path; 1 retries for current HEAD</td>', report)
        self.assertIn('previous-head', report)
        logged = [json.loads(line) for line in log_path.read_text().splitlines() if line.strip()]
        current = [row for row in logged if row.get('report_path') == str(self.report) and row.get('head') == head and row.get('attempt') == 3]
        self.assertEqual(len(current), 1)
        self.assertEqual(current[0]['cross_head_attempts'], 1)

    def test_main_rejects_stale_source_body(self):
        path = self.base / 'work/hierarchical/deep/deep-01.txt'
        original = path.read_text()
        path.write_text(original.replace('A receiving session begins', 'A stale receiving session begins', 1))
        payload = self.assert_failed_stage(self.run_validator(), 'source_artifacts', 'final artifacts differ from generator source')
        mismatches = json.dumps(payload['errors'], ensure_ascii=False)
        self.assertIn('HTML', mismatches)
        self.assertIn('plain text', mismatches)
        path.write_text(original)
        generator = self.base / 'work/hierarchical/build_guide.py'
        self.command(sys.executable, str(generator))
        cases = [
            ('quick-start', 'work/hierarchical/build_guide.py', 'A complete reception session starts', 'A stale coordinated quick-start edit'),
            ('scope', 'work/hierarchical/build_guide.py', 'This guide contains 66 user features', 'This stale coordinated scope edit contains 66 user features'),
            ('dependency', 'work/hierarchical/build_guide.py', 'These names describe application usage only', 'These stale coordinated dependency names describe application usage only'),
            ('chapter-intro', 'work/hierarchical/build_guide.py', 'Choose a permitted receiver, condition its I/Q stream', 'Choose a stale coordinated chapter receiver, condition its I/Q stream'),
            ('integration-01', 'work/hierarchical/integration/integration-01.txt', 'This appendix describes the receiver as one connected signal chain', 'This stale coordinated signal-chain appendix describes the receiver as one connected signal chain'),
            ('integration-02', 'work/hierarchical/integration/integration-02.txt', 'This appendix treats application state, the interface, audio routing, and remote control', 'This stale coordinated application appendix treats application state, the interface, audio routing, and remote control'),
            ('integration-03', 'work/hierarchical/integration/integration-03.txt', 'This appendix explains how to choose between ordinary analog reception', 'This stale coordinated decoder appendix explains how to choose between ordinary analog reception'),
            ('integration-04', 'work/hierarchical/integration/integration-04.txt', 'This appendix describes how the selectable RF inputs, Brown Audio output, shared microphone', 'This stale coordinated input/audio appendix describes how the selectable RF inputs, Brown Audio output, shared microphone'),
        ]
        for label, relative, old, new in cases:
            with self.subTest(section=label):
                source = self.base / relative
                original = source.read_text()
                try:
                    self.assertIn(old, original)
                    source.write_text(original.replace(old, new, 1))
                    self.command(sys.executable, str(generator))
                    payload = self.assert_failed_stage(self.run_validator(), 'source_artifacts', 'reviewed non-feature source changed')
                    section = 'quick-start/scope/dependencies/chapter-intro' if relative.endswith('build_guide.py') else Path(relative).stem
                    self.assertIn(section, json.dumps(payload['errors'], ensure_ascii=False))
                finally:
                    source.write_text(original)
                    self.command(sys.executable, str(generator))

    def test_main_rejects_isolated_non_feature_artifact_mutations(self):
        generator = self.base / 'work/hierarchical/build_guide.py'
        html_path = self.base / 'final/documentation/index.html'
        plain_path = self.base / 'final/documentation/specification.txt'
        handoff_path = self.base / 'final/user-facing-documentation.txt'
        metrics_path = self.base / 'work/hierarchical/build-metrics.json'
        cases = [
            ('quick-start', 'A complete reception session starts', 'A stale isolated quick-start artifact edit'),
            ('integration-01', 'This appendix describes the receiver as one connected signal chain', 'This stale isolated signal-chain artifact edit describes the receiver as one connected signal chain'),
        ]
        for label, old, new in cases:
            with self.subTest(section=label):
                artifacts = [html_path, plain_path, handoff_path]
                originals = {path: path.read_text() for path in artifacts}
                original_metrics = metrics_path.read_text()
                try:
                    for path in artifacts:
                        self.assertIn(old, originals[path])
                        path.write_text(originals[path].replace(old, new, 1))
                    metrics = json.loads(original_metrics)
                    metrics.update({
                        'html_bytes': html_path.stat().st_size, 'html_sha256': validator.digest(html_path),
                        'plain_text_bytes': plain_path.stat().st_size,
                    })
                    metrics_path.write_text(json.dumps(metrics))
                    payload = self.assert_failed_stage(self.run_validator(), 'source_artifacts', 'final artifacts differ from generator source')
                    statuses = {item['name']: item['status'] for item in payload['stages']}
                    self.assertEqual(statuses.get('artifacts'), 'PASS', payload)
                    self.assertIn('generated non-feature content', json.dumps(payload['errors'], ensure_ascii=False))
                finally:
                    for path, content in originals.items():
                        path.write_text(content)
                    metrics_path.write_text(original_metrics)
                    self.command(sys.executable, str(generator))
                clean = self.run_validator()
                self.assertEqual(clean.returncode, 0, self.payload(clean))

    def test_main_rejects_coordinated_template_mutation(self):
        generator = self.base / 'work/hierarchical/build_guide.py'
        original = generator.read_text()
        try:
            self.assertIn('background:#111820', original)
            generator.write_text(original.replace('background:#111820', 'background:#111821', 1))
            self.command(sys.executable, str(generator))
            payload = self.assert_failed_stage(self.run_validator(), 'source_artifacts', 'reviewed non-feature source changed')
            self.assertIn('generator-template', json.dumps(payload['errors'], ensure_ascii=False))
        finally:
            generator.write_text(original)
            self.command(sys.executable, str(generator))
        clean = self.run_validator()
        self.assertEqual(clean.returncode, 0, self.payload(clean))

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
            'status': 'FAIL', 'errors': [{'name': 'matching failure', 'status': 'FAIL'}], 'testsRun': 4,
            'counts': {'PASS': 2, 'FAIL': 1, 'ERROR': 1, 'SKIP': 0},
            'tests': [
                {'name': 'matching case', 'status': 'PASS', 'duration_seconds': 0.1},
                {'name': 'matching failure', 'status': 'FAIL', 'duration_seconds': 0.2},
                {'name': 'before-only case', 'status': 'PASS', 'duration_seconds': 0.3},
                {'name': 'before-only error', 'status': 'ERROR', 'duration_seconds': 0.4},
            ],
        }))
        after.write_text(json.dumps({
            'status': 'PASS', 'errors': [], 'testsRun': 5,
            'counts': {'PASS': 5, 'FAIL': 0, 'ERROR': 0, 'SKIP': 0},
            'tests': [
                {'name': 'matching case', 'status': 'PASS', 'duration_seconds': 0.1},
                {'name': 'matching failure', 'status': 'PASS', 'duration_seconds': 0.2},
                {'name': 'current-only one', 'status': 'PASS', 'duration_seconds': 0.3},
                {'name': 'current-only two', 'status': 'PASS', 'duration_seconds': 0.4},
                {'name': 'current-only three', 'status': 'PASS', 'duration_seconds': 0.5},
            ],
        }))
        result = self.run_validator('--unit-results', str(after), '--unit-results-before', str(before))
        payload = self.payload(result)
        self.assertEqual(result.returncode, 0, payload)
        population = payload['unit_tests']['population']
        self.assertEqual(population['matching'], 2)
        self.assertEqual(population['before_only'], 2)
        self.assertEqual(population['current_only'], 3)
        self.assertEqual(population['before_counts'], {'PASS': 2, 'FAIL': 1, 'ERROR': 1, 'SKIP': 0})
        self.assertEqual(population['current_counts'], {'PASS': 5, 'FAIL': 0, 'ERROR': 0, 'SKIP': 0})
        report = self.report.read_text()
        self.assertIn('before-only error', report)
        self.assertIn('current-only one', report)
        self.assertIn('<td>Matching test names</td><td>2</td><td>2</td><td>+0</td>', report)
        self.assertIn('<td>Before-only test names</td><td>2</td><td>0</td><td>-2</td>', report)
        self.assertIn('<td>Current-only test names</td><td>0</td><td>3</td><td>+3</td>', report)
        self.assertIn('<td>Unit test population (raw)</td><td>4</td><td>5</td><td>n/a</td>', report)
        self.assertNotIn('<td>Unit tests</td><td>4</td><td>5</td><td>+1</td>', report)

    def test_unit_results_reject_invalid_status(self):
        path = self.root / 'unit-invalid.json'
        path.write_text(json.dumps({
            'status': 'PASS', 'errors': [], 'testsRun': 1,
            'counts': {'PASS': 0, 'FAIL': 1, 'ERROR': 0, 'SKIP': 0},
            'tests': [{'name': 'invalid case', 'status': 'FAIL'}],
        }))
        self.assert_failed_stage(self.run_validator('--unit-results', str(path)), 'unit_tests', 'unit tests or directed fixtures did not pass')

    def test_unit_results_reject_inconsistent_before_status(self):
        after = self.root / 'unit-after-status.json'
        after.write_text(json.dumps({
            'status': 'PASS', 'errors': [], 'testsRun': 1,
            'counts': {'PASS': 1, 'FAIL': 0, 'ERROR': 0, 'SKIP': 0},
            'tests': [{'name': 'current case', 'status': 'PASS'}],
        }))
        cases = [
            ('pass_with_fail_row', 'PASS', {'PASS': 0, 'FAIL': 1, 'ERROR': 0, 'SKIP': 0}, [{'name': 'before failure', 'status': 'FAIL'}]),
            ('fail_with_pass_row', 'FAIL', {'PASS': 1, 'FAIL': 0, 'ERROR': 0, 'SKIP': 0}, [{'name': 'before pass', 'status': 'PASS'}]),
        ]
        for label, status, counts, rows in cases:
            with self.subTest(case=label):
                before = self.root / f'unit-before-{label}.json'
                before.write_text(json.dumps({
                    'status': status, 'errors': [], 'testsRun': 1, 'counts': counts, 'tests': rows,
                }))
                self.assert_failed_stage(
                    self.run_validator('--unit-results', str(after), '--unit-results-before', str(before)),
                    'unit_tests', 'unit test before status does not match test rows',
                )


if __name__ == '__main__':
    unittest.main()
