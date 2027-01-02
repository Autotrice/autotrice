"""Tests for scripts/gen_proto_registry.py: run `python -m unittest tests/scripts/test_gen_proto_registry.py`."""
import contextlib
import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "scripts"))
import gen_proto_registry as g  # noqa: E402

PROTO = """
syntax = "proto2";
import "game_commands.proto";
// optional int32 commented = 99;
/* optional int32 blocked = 98; */
message Command_Foo {
    extend GameCommand {
        optional Command_Foo ext = 1300;
    }
    enum Kind { option allow_alias = true; NONE = 0; SOME = -1; }
    message Part { optional string url = 2 [default = "http://x;{"]; }
    oneof which { uint32 a = 3; uint32 b = 4; }
    repeated Part parts = 1;
}
"""


class Generator(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.proto = os.path.join(self.dir, "command_foo.proto")
        self.out = os.path.join(self.dir, "registry.md")
        self.write(PROTO)

    def write(self, text):
        with open(self.proto, "w", encoding="utf-8") as f:
            f.write(text)

    def run_main(self, *extra):
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            return g.main(["--proto-dir", self.dir, "--out", self.out] + list(extra))

    def test_numbers_are_filed_under_their_own_block(self):
        r = g.read_registry(self.dir)
        self.assertEqual(r["extend"], {"GameCommand": [(1300, "Command_Foo", "ext", "command_foo.proto")]})
        self.assertEqual(r["enum"], {"Command_Foo.Kind": [(0, "NONE"), (-1, "SOME")]})
        self.assertEqual(r["message"], {"Command_Foo": [(3, "a"), (4, "b"), (1, "parts")],
                                        "Command_Foo.Part": [(2, "url")]})

    def test_reserved_numbers_are_listed(self):
        self.write("""
        message Old {
            reserved 5, 6, 9 to 11, 20 to max;
            reserved "gone", "also_gone";
            optional int32 a = 7;
            enum Kind { reserved -2; ONE = 1; }
        }
        """)
        r = g.read_registry(self.dir)
        self.assertEqual(r["reserved"], {("message", "Old"): [(5, 5), (6, 6), (9, 11), (20, "max")],
                                         ("enum", "Old.Kind"): [(-2, -2)]})
        text = g.render(r)
        self.assertIn("### `Old`\n\n- 5 reserved\n- 6 reserved\n- 7 `a`\n- 9 to 11 reserved\n- 20 to max reserved\n", text)
        self.assertIn("### `Old.Kind`\n\n- -2 reserved\n- 1 `ONE`\n", text)

    def test_check_fails_until_the_document_matches_the_protos(self):
        self.assertEqual(self.run_main("--check"), 1)
        self.assertEqual(self.run_main(), 0)
        self.assertEqual(self.run_main("--check"), 0)
        self.write(PROTO.replace("1300", "1301"))
        self.assertEqual(self.run_main("--check"), 1)

    def test_malformed_extend_field_raises_value_error(self):
        self.write("extend GameCommand { ext = 1300; }\n")
        with self.assertRaises(ValueError):
            g.read_registry(self.dir)


if __name__ == "__main__":
    unittest.main()
