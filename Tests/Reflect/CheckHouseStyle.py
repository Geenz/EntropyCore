"""Fails on house-style violations in C/C++ and Python sources, and on SWIG invocations outside SwigComparison."""

import argparse
import ast
import re
import sys
from pathlib import Path

C_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hpp", ".hxx", ".inl"}
RAW_OPEN = re.compile(r'R"([^()\\ ]{0,16})\(')
NUMBER_TAIL = re.compile(r"\b\d[\w']*$")
KEYWORD = re.compile(r"\b(if|for|while|else)\b")
SWIG_CALL = re.compile(r'\$\{SWIG\}"?\s+-(?:c\+\+|outfile|csharp|python|Werror|module|c)(?=[\s"=]|$)')


def blank_out(text):
    return re.sub(r"[^\n]", " ", text)


def mask(text):
    """Blanks comments and the contents of string and character literals, keeping every newline."""
    out = []
    index = 0
    length = len(text)

    while index < length:
        pair = text[index:index + 2]
        char = text[index]
        raw = None

        if char == '"' and index > 0 and text[index - 1] == "R":
            raw = RAW_OPEN.match(text, index - 1)

        if pair == "//":
            end = text.find("\n", index)
            if end < 0:
                end = length
            out.append(blank_out(text[index:end]))
            index = end
        elif pair == "/*":
            end = text.find("*/", index + 2)
            if end < 0:
                end = length
            else:
                end += 2
            out.append(blank_out(text[index:end]))
            index = end
        elif raw is not None:
            closing = ")" + raw.group(1) + '"'
            end = text.find(closing, raw.end())
            if end < 0:
                end = length
            else:
                end += len(closing)
            out.append('"' + blank_out(text[index + 1:end - 1]) + '"')
            index = end
        elif char == '"' or (char == "'" and not NUMBER_TAIL.search(text[max(0, index - 32):index])):
            end = index + 1

            while end < length and text[end] != char and text[end] != "\n":
                if text[end] == "\\":
                    end += 1
                end += 1

            out.append(char + blank_out(text[index + 1:end]) + char)
            index = end + 1
        else:
            out.append(char)
            index += 1

    return "".join(out)


class Source:
    """Masked view of one C-like file: code text with preprocessor lines blanked, plus per-line facts."""

    def __init__(self, path):
        original = Path(path).read_text(encoding="utf8")
        self.path = path
        self.original = original.split("\n")
        masked = mask(original).split("\n")
        self.preproc = []
        self.code = []
        continued = False

        for line in masked:
            is_preproc = continued or line.lstrip().startswith("#")
            continued = is_preproc and line.rstrip().endswith("\\")
            self.preproc.append(is_preproc)

            if is_preproc:
                self.code.append("")
            else:
                self.code.append(line)

        self.text = "\n".join(self.code)
        self.starts = []
        offset = 0

        for line in self.code:
            self.starts.append(offset)
            offset += len(line) + 1

    def line_of(self, position):
        low = 0
        high = len(self.starts) - 1

        while low < high:
            middle = (low + high + 1) // 2

            if self.starts[middle] <= position:
                low = middle
            else:
                high = middle - 1

        return low

    def is_blank(self, line):
        return self.original[line].strip() == ""

    def is_comment(self, line):
        return not self.preproc[line] and self.code[line].strip() == "" and not self.is_blank(line)

    def skip_space(self, position):
        while position < len(self.text) and self.text[position].isspace():
            position += 1

        return position

    def match(self, position, open_char, close_char):
        depth = 0

        for index in range(position, len(self.text)):
            char = self.text[index]

            if char == open_char:
                depth += 1
            elif char == close_char:
                depth -= 1

                if depth == 0:
                    return index

        return -1


def report(problems, source, line, message):
    problems.add((line + 1, f"{source.path}:{line + 1}: {message}"))


def condition_end(source, keyword_end):
    """Returns the offset after the parenthesized condition that follows a keyword, or -1."""
    position = source.skip_space(keyword_end)
    rest = source.text[position:position + 16]

    for qualifier in ("constexpr", "consteval"):
        if rest.startswith(qualifier):
            position = source.skip_space(position + len(qualifier))

    if position >= len(source.text) or source.text[position] != "(":
        return -1

    close = source.match(position, "(", ")")
    if close < 0:
        return -1

    return close + 1


def check_body(source, problems, brace, keyword):
    """Checks that a braced body starts and ends on lines of its own; returns the closing brace offset."""
    line = source.line_of(brace)
    tail = source.code[line][brace - source.starts[line] + 1:]

    if tail.strip() != "":
        report(problems, source, line, f"body of '{keyword}' shares its opening line")

    close = source.match(brace, "{", "}")
    if close < 0:
        return -1

    close_line = source.line_of(close)
    head = source.code[close_line][:close - source.starts[close_line]]

    if close_line != line and head.strip() != "":
        report(problems, source, close_line, f"closing brace of '{keyword}' shares its line with code")

    return close


def body_after(source, problems, position, keyword):
    """Handles what follows a condition or else: a braced body, or a violation. Returns the closing brace offset."""
    position = source.skip_space(position)

    if position >= len(source.text) or source.text[position] != "{":
        line = source.line_of(min(position, len(source.text) - 1))
        report(problems, source, line, f"body of '{keyword}' is not braced")
        return -1

    return check_body(source, problems, position, keyword)


def chain_end(source, problems, keyword_match):
    """Walks an if/else chain or loop from its first keyword and returns its last closing brace offset."""
    keyword = keyword_match.group(1)
    position = keyword_match.end()
    last = -1

    while True:
        if keyword != "else":
            position = condition_end(source, position)

            if position < 0:
                return -1

        last = body_after(source, problems, position, keyword)
        if last < 0:
            return -1

        following = KEYWORD.match(source.text, source.skip_space(last + 1))

        if following is None or following.group(1) != "else" or keyword == "while" or keyword == "for":
            return last

        keyword = "else"
        position = following.end()
        after = source.skip_space(position)
        inner = KEYWORD.match(source.text, after)

        if inner is not None and inner.group(1) == "if":
            keyword = "if"
            position = inner.end()


def check_blank_lines(source, problems, keyword_match, last):
    line = source.line_of(keyword_match.start())
    start = source.starts[line]

    if source.code[line][:keyword_match.start() - start].strip() == "" and line > 0:
        above = line - 1
        text = source.code[above].strip()
        allowed = source.is_blank(above) or source.preproc[above] or source.is_comment(above)

        if not allowed and not text.endswith("{") and not text.endswith(":"):
            report(problems, source, line, "no blank line before block")

    close_line = source.line_of(last)
    rest = source.code[close_line][last - source.starts[close_line] + 1:]

    if rest.strip() != "" or close_line + 1 >= len(source.code):
        return

    below = close_line + 1
    text = source.code[below].strip()
    allowed = source.is_blank(below) or source.preproc[below] or text.startswith("}")

    if not allowed and not text.startswith("case ") and not text.startswith("default"):
        report(problems, source, close_line, "no blank line after block")


def check_cpp(path):
    source = Source(path)
    problems = set()

    for line, text in enumerate(source.code):
        if text.strip() == "{":
            report(problems, source, line, "opening brace is not on the statement line")

        if "?" in text:
            report(problems, source, line, "ternary expression")

    for keyword_match in KEYWORD.finditer(source.text):
        keyword = keyword_match.group(1)
        before = source.text[:keyword_match.start()].rstrip()

        if keyword == "else" or before.endswith("else"):
            continue

        if keyword == "while" and before.endswith("}"):
            tail = condition_end(source, keyword_match.end())
            if tail > 0 and source.text[source.skip_space(tail):source.skip_space(tail) + 1] == ";":
                continue

        last = chain_end(source, problems, keyword_match)
        if last < 0:
            continue

        check_blank_lines(source, problems, keyword_match, last)

    return problems


def check_python(path):
    text = Path(path).read_text(encoding="utf8")
    problems = set()

    try:
        tree = ast.parse(text)
    except SyntaxError as error:
        problems.add((error.lineno or 0, f"{path}:{error.lineno}: syntax error: {error.msg}"))
        return problems

    for node in ast.walk(tree):
        if isinstance(node, ast.IfExp):
            problems.add((node.lineno, f"{path}:{node.lineno}: conditional expression"))

    return problems


def strip_cmake_comments(text):
    lines = []

    for line in text.split("\n"):
        quoted = False
        cut = len(line)

        for index, char in enumerate(line):
            if char == '"':
                quoted = not quoted
            elif char == "#" and not quoted:
                cut = index
                break

        lines.append(line[:cut])

    return "\n".join(lines)


def check_swig_invocations(directory):
    root = Path(directory)
    problems = set()

    for path in sorted(root.rglob("*.cmake")):
        if path.relative_to(root).parts[0] == "SwigComparison":
            continue

        text = strip_cmake_comments(path.read_text(encoding="utf8"))

        for found in SWIG_CALL.finditer(text):
            line = text.count("\n", 0, found.start()) + 1
            problems.add((line, f"{path}:{line}: swig invocation outside SwigComparison"))

    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="*")
    parser.add_argument("--swig-invocations", metavar="DIR")
    arguments = parser.parse_args()

    if not arguments.paths and arguments.swig_invocations is None:
        parser.error("give source paths, --swig-invocations, or both")

    failed = False

    for path in arguments.paths:
        suffix = Path(path).suffix

        if suffix in C_SUFFIXES:
            problems = check_cpp(path)
        elif suffix == ".py":
            problems = check_python(path)
        else:
            problems = {(0, f"{path}:0: unsupported file type '{suffix}'")}

        for _, message in sorted(problems):
            failed = True
            print(message)

    if arguments.swig_invocations is not None:
        for _, message in sorted(check_swig_invocations(arguments.swig_invocations)):
            failed = True
            print(message)

    if failed:
        return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
