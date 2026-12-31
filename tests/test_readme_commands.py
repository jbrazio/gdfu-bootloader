from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


class ReadmeCommandTests(unittest.TestCase):
    def test_readme_host_test_commands_build_and_run(self) -> None:
        """Catches README test commands that no longer link after a source file is added."""
        root = Path(__file__).parents[1]
        lines = [line for line in (root / "README.md").read_text().splitlines() if line.startswith("cc ")]
        self.assertTrue(lines, "README has no cc test commands")
        with tempfile.TemporaryDirectory() as output:
            for line in lines:
                build, _, _ = line.partition(" && ")
                args = shlex.split(build)
                out = args.index("-o")
                binary = Path(output) / Path(args[out + 1]).name
                args[out + 1] = str(binary)
                with self.subTest(command=build):
                    subprocess.run(args, cwd=root, check=True)
                    subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
