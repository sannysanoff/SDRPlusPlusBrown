import unittest

import validate_specification as validator


class MarkupTests(unittest.TestCase):
    def test_visible_text_decodes_entities_and_collapses_whitespace(self):
        self.assertEqual(validator.visible('<p>A &amp; B</p>\n<p>C</p>'), 'A & B C')

    def test_balanced_markup_passes(self):
        self.assertEqual(validator.markup_errors('<div><p>ok</p></div>'), [])

    def test_unbalanced_markup_fails_closed(self):
        self.assertTrue(validator.markup_errors('<div><p>bad</div>'))

    def test_internal_anchors_are_self_contained(self):
        self.assertEqual(validator.self_containment_errors('<a href="#ok">ok</a>'), [])

    def test_external_references_are_rejected(self):
        document = '<script src="app.js"></script><a href="other.html">other</a><style>@import "x";</style>'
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

    def test_plain_feature_heading_mismatch_is_rejected(self):
        with self.assertRaises(ValueError):
            validator.plain_feature_bodies('FEATURE 001 — Demo', [0])


class MetricTests(unittest.TestCase):
    def test_numeric_delta_has_sign_and_grouping(self):
        self.assertEqual(validator.delta(1000, 1003), '+3')
        self.assertEqual(validator.delta('before', 3), 'n/a')


if __name__ == '__main__':
    unittest.main()
