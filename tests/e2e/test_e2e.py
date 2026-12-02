#!/usr/bin/env python3
"""E2E-тесты ВышBuild: работают против поднятого стека (docker compose up).

Запуск:
    python3 tests/e2e/test_e2e.py -v
    E2E_FAILURE_TESTS=1 python3 tests/e2e/test_e2e.py -v   # + остановка сервисов
"""
import io
import json
import os
import subprocess
import time
import unittest
import urllib.error
import urllib.parse
import urllib.request
import uuid
import zipfile

GATEWAY = os.environ.get("GATEWAY_URL", "http://localhost:8080").rstrip("/")
FAILURE_TESTS = os.environ.get("E2E_FAILURE_TESTS") == "1"
PROJECT_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))

GOOD_MAIN = "#include <iostream>\nint main() { std::cout << 1; return 0; }\n"


def make_zip(files):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, content in files.items():
            archive.writestr(name, content)
    return buffer.getvalue()


def good_zip(extra=""):
    return make_zip({"main.cpp": GOOD_MAIN + extra, "README.md": ""})


def request(method, path, data=None, headers=None, timeout=60):
    req = urllib.request.Request(
        GATEWAY + path, data=data, method=method, headers=headers or {}
    )
    try:
        with urllib.request.urlopen(req, timeout=timeout) as response:
            return response.status, response.read()
    except urllib.error.HTTPError as error:
        return error.code, error.read()


def get_json(path):
    status, body = request("GET", path)
    return status, json.loads(body.decode("utf-8"))


def get_text(path):
    status, body = request("GET", path)
    return status, body.decode("utf-8")


def submit(student, assignment, filename, data):
    query = urllib.parse.urlencode(
        {"student": student, "assignment_id": assignment, "filename": filename},
        quote_via=urllib.parse.quote,
    )
    status, body = request(
        "POST",
        "/submissions?" + query,
        data=data,
        headers={"Content-Type": "application/zip"},
    )
    return status, json.loads(body.decode("utf-8"))


def wait_until_ok(timeout=90):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            status, body = get_json("/health")
            if status == 200 and body.get("status") == "ok":
                return
        except Exception:
            pass
        time.sleep(2)
    raise AssertionError("Сервисы не стали доступны за %s секунд" % timeout)


def compose(*args):
    subprocess.run(["docker", "compose", *args], cwd=PROJECT_DIR, check=True)


class E2EBase(unittest.TestCase):
    def setUp(self):
        suffix = uuid.uuid4().hex[:8]
        self.assignment = "E2E-" + suffix
        self.student = "student-" + suffix

    def reports(self):
        status, body = get_json("/assignments/%s/reports" % self.assignment)
        self.assertEqual(status, 200)
        return body


class SubmissionTests(E2EBase):
    def test_health_is_ok(self):
        status, body = get_json("/health")
        self.assertEqual(status, 200)
        self.assertEqual(body["gateway"], "ok")
        self.assertEqual(body["store"], "up")
        self.assertEqual(body["analyze"], "up")

    def test_valid_submission_creates_successful_report(self):
        status, body = submit(self.student, self.assignment, "hw.zip", good_zip())
        self.assertEqual(status, 201, body)
        self.assertEqual(body["submission"]["version"], 1)
        self.assertFalse(body["submission"]["replaced"])
        self.assertEqual(body["report"]["status"], "SUCCESS")
        self.assertTrue(body["report"]["success"])
        self.assertEqual(body["report"]["main_file"], "main.cpp")

        summary = self.reports()
        self.assertEqual((summary["total"], summary["passed"], summary["failed"]), (1, 1, 0))

    def test_resubmission_replaces_file_and_report(self):
        submit(self.student, self.assignment, "hw.zip", good_zip())
        status, body = submit(self.student, self.assignment, "hw2.zip", good_zip("// v2\n"))
        self.assertEqual(status, 200, body)
        self.assertTrue(body["submission"]["replaced"])
        self.assertEqual(body["submission"]["version"], 2)
        self.assertEqual(body["report"]["version"], 2)
        self.assertEqual(self.reports()["total"], 1)

    def test_resubmission_can_fix_a_failed_report(self):
        broken = make_zip({"main.cpp": "int helper() { return 1; }\n", "README.md": ""})
        status, body = submit(self.student, self.assignment, "hw.zip", broken)
        self.assertEqual(status, 201, body)
        self.assertEqual(body["report"]["status"], "FAILED")

        status, body = submit(self.student, self.assignment, "hw.zip", good_zip())
        self.assertEqual(status, 200, body)
        self.assertEqual(body["report"]["status"], "SUCCESS")
        summary = self.reports()
        self.assertEqual((summary["passed"], summary["failed"]), (1, 0))

    def test_identical_file_twice_in_a_row_is_rejected(self):
        data = good_zip()
        status, _ = submit(self.student, self.assignment, "hw.zip", data)
        self.assertEqual(status, 201)

        status, body = submit(self.student, self.assignment, "hw.zip", data)
        self.assertEqual(status, 409, body)
        self.assertEqual(body["error"], "duplicate_submission")
        self.assertEqual(self.reports()["reports"][0]["version"], 1)

    def test_same_file_is_allowed_after_a_different_one(self):
        first = good_zip()
        second = good_zip("// other\n")
        self.assertEqual(submit(self.student, self.assignment, "a.zip", first)[0], 201)
        self.assertEqual(submit(self.student, self.assignment, "b.zip", second)[0], 200)
        self.assertEqual(submit(self.student, self.assignment, "a.zip", first)[0], 200)

    def test_submission_without_main_fails_check(self):
        data = make_zip({"main.cpp": "// int main() {}\nint x;\n", "README.md": ""})
        status, body = submit(self.student, self.assignment, "hw.zip", data)
        self.assertEqual(status, 201, body)
        self.assertEqual(body["report"]["status"], "FAILED")
        checks = {c["name"]: c["passed"] for c in body["report"]["checks"]}
        self.assertFalse(checks["main_function_found"])
        self.assertTrue(checks["readme_present"])

    def test_submission_without_readme_fails_check(self):
        data = make_zip({"main.cpp": GOOD_MAIN})
        status, body = submit(self.student, self.assignment, "hw.zip", data)
        self.assertEqual(status, 201, body)
        checks = {c["name"]: c["passed"] for c in body["report"]["checks"]}
        self.assertFalse(checks["readme_present"])
        self.assertEqual(self.reports()["failed"], 1)

    def test_invalid_extension_is_rejected(self):
        status, body = submit(self.student, self.assignment, "hw.txt", good_zip())
        self.assertEqual(status, 400)
        self.assertEqual(body["error"], "invalid_extension")

    def test_empty_file_is_rejected(self):
        status, body = submit(self.student, self.assignment, "empty.zip", b"")
        self.assertEqual(status, 400)
        self.assertEqual(body["error"], "empty_file")

    def test_non_zip_content_is_rejected(self):
        status, body = submit(self.student, self.assignment, "fake.zip", b"hello, I am not a zip")
        self.assertEqual(status, 400)
        self.assertEqual(body["error"], "not_a_zip")

    def test_terminal_report_contains_student_and_exit_code(self):
        submit(self.student, self.assignment, "hw.zip", good_zip())
        status, text = get_text("/assignments/%s/reports/text" % self.assignment)
        self.assertEqual(status, 200)
        self.assertIn("vyshbuild report", text)
        self.assertIn(self.student, text)
        self.assertIn("[ OK ]", text)
        self.assertIn("exit code: 0", text)

    def test_terminal_report_for_failed_work_has_nonzero_exit_code(self):
        data = make_zip({"main.cpp": "int x;\n", "README.md": ""})
        submit(self.student, self.assignment, "hw.zip", data)
        _, text = get_text("/assignments/%s/reports/text" % self.assignment)
        self.assertIn("[FAIL]", text)
        self.assertIn("exit code: 1", text)

    def test_unknown_assignment_has_empty_report(self):
        summary = self.reports()
        self.assertEqual(summary["total"], 0)

    def test_cyrillic_student_name_round_trip(self):
        student = "Иванов Иван " + uuid.uuid4().hex[:6]
        status, body = submit(student, self.assignment, "hw.zip", good_zip())
        self.assertEqual(status, 201, body)
        self.assertEqual(body["report"]["student"], student)
        _, text = get_text("/assignments/%s/reports/text" % self.assignment)
        self.assertIn(student, text)

    def test_student_filter_in_terminal_report(self):
        other = self.student + "-other"
        submit(self.student, self.assignment, "hw.zip", good_zip())
        submit(other, self.assignment, "hw.zip", good_zip("// x\n"))
        query = urllib.parse.urlencode({"student": self.student})
        _, text = get_text("/assignments/%s/reports/text?%s" % (self.assignment, query))
        self.assertIn(self.student, text)
        self.assertNotIn(other, text)

    def test_openapi_and_docs_are_served(self):
        status, body = request("GET", "/openapi.yaml")
        self.assertEqual(status, 200)
        self.assertIn(b"openapi:", body)
        self.assertEqual(request("GET", "/docs")[0], 200)
        self.assertEqual(request("GET", "/")[0], 200)


@unittest.skipUnless(FAILURE_TESTS, "Задайте E2E_FAILURE_TESTS=1 для тестов с остановкой сервисов")
class FailureTests(E2EBase):
    def test_store_down_gives_clear_error(self):
        compose("stop", "store")
        self.addCleanup(wait_until_ok)
        self.addCleanup(compose, "start", "store")

        status, body = submit(self.student, self.assignment, "hw.zip", good_zip())
        self.assertEqual(status, 503, body)
        self.assertEqual(body["error"], "store_unavailable")

        _, health = get_json("/health")
        self.assertEqual(health["store"], "down")
        self.assertEqual(health["status"], "degraded")

    def test_analyze_down_gives_clear_error_and_recovers(self):
        data = good_zip()
        compose("stop", "analyze")
        self.addCleanup(wait_until_ok)
        self.addCleanup(compose, "start", "analyze")

        status, body = submit(self.student, self.assignment, "hw.zip", data)
        self.assertEqual(status, 503, body)
        self.assertEqual(body["error"], "analyze_unavailable")

        status, _ = get_json("/assignments/%s/reports" % self.assignment)
        self.assertEqual(status, 503)

        compose("start", "analyze")
        wait_until_ok()
        status, body = submit(self.student, self.assignment, "hw.zip", data)
        self.assertEqual(status, 201, body)
        self.assertEqual(body["report"]["status"], "SUCCESS")


if __name__ == "__main__":
    unittest.main()
    