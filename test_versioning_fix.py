#!/usr/bin/env python3
"""
Test script to validate the versioning fix
==========================================

This script demonstrates that the versioning issue has been resolved
and shows how the enhanced version manager behaves in different scenarios.
"""

import sys
import os

# Add the project root to the path
project_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, project_root)

import scripts.version_manager as vm

def test_scenario(name, commits, files, expected, breaking_footer=False):
    """Test a specific scenario and verify the expected result."""
    print(f"\n📋 Testing: {name}")
    print("=" * (len(name) + 11))
    
    manager = vm.VersionManager(dry_run=True)
    result = manager.determine_version_increment(commits, files, breaking_footer=breaking_footer)
    
    status = "✅ PASS" if result == expected else "❌ FAIL"
    print(f"Expected: {expected}")
    print(f"Got: {result}")
    print(f"Status: {status}")
    
    return result == expected

def main():
    print("🔍 ESP32 Smart Monitor - Versioning Fix Validation")
    print("==================================================")
    
    # Test scenarios
    scenarios = [
        {
            "name": "Infrastructure-only changes",
            "commits": ["Update CI workflow", "Add deployment scripts"],
            "files": [".github/workflows/ci.yml", "scripts/deploy.sh", "k8s/service.yaml"],
            "expected": "none"
        },
        {
            "name": "Source code bug fix",
            "commits": ["Fix memory leak in MQTT client"],
            "files": ["src/mqtt_manager.cpp"],
            "expected": "patch"
        },
        {
            "name": "New feature addition",
            "commits": ["Add DNS monitoring feature"],
            "files": ["src/dns_manager.cpp", "src/dns_manager.h"],
            "expected": "minor"
        },
        {
            "name": "Manual override via commit message",
            "commits": ["Add comprehensive logging [no-version]"],
            "files": ["src/logger.cpp", "src/logger.h"],
            "expected": "none"
        },
        {
            "name": "Large initial setup (original problematic scenario)",
            "commits": ["Automatic version update to v2.6.0"],
            "files": [
                ".github/copilot-instructions.md", ".github/workflows/build-and-tag.yml",
                ".gitignore", ".vscode/arduino.json", ".vscode/extensions.json",
                "CHANGES.md", "README.md", "credentials.template.cpp", "credentials.template.h",
                "docs/VERSION_TAGGING.md", "features.md", "k8s/Dockerfile",
                "k8s/deployment.yaml", "scripts/version_manager.py", "scripts/deploy_web.sh",
                "src/config.cpp", "src/config.h", "src/main.cpp", "src/mqtt_manager.cpp",
                "web/app.js", "web/index.html"
            ] * 4,  # 80 files total to trigger initial setup detection
            "expected": "none"
        },
        {
            # The commits between v5.1.0 and #62: two fixes that touched seven
            # source and test files. The file count alone used to make this 6.0.0.
            "name": "Typed fix commits across many files stay a patch",
            "commits": [
                "fix(ota): move OTA hashing off mbedtls/sha256.h so platform 9 builds (#61)",
                "Merge pull request #59 from Josh-Archer/codex/version-job-errors-20261211",
                "build: pin Espressif 32 to the last working OTA toolchain",
                "fix(ci): stop firmware tagging when a version commit or push fails",
            ],
            "files": [
                ".github/workflows/build-and-tag.yml", "docs/OTA_SIGNING.md", "platformio.ini",
                "src/ota_crypto.cpp", "src/ota_crypto.h", "src/ota_manager.cpp",
                "src/ota_sha256.cpp", "src/ota_sha256.h", "test_ota_sha256.py",
                "tests/test_ota_sha256.cpp",
            ],
            "expected": "patch"
        },
        {
            "name": "A typed feature among fixes is capped at minor",
            "commits": ["feat(web): add usage bars", "fix: correct heap reading"],
            "files": [
                "src/web_server.cpp", "src/web_server.h", "src/heap.cpp", "src/heap.h",
                "src/main.cpp", "src/config.h", "src/telnet.cpp",
            ],
            "expected": "minor"
        },
        {
            "name": "A breaking marker leaves the major bump alone",
            "commits": ["fix(ota)!: change the OTA upload framing", "fix: correct heap reading"],
            "files": [
                "src/ota_manager.cpp", "src/ota_crypto.cpp", "src/ota_crypto.h",
                "src/ota_sha256.cpp", "src/ota_sha256.h", "src/main.cpp",
            ],
            "expected": "major"
        },
        {
            "name": "One untyped commit leaves the scoring alone",
            "commits": ["fix: correct heap reading", "Rewrite the OTA manager"],
            "files": [
                "src/ota_manager.cpp", "src/ota_crypto.cpp", "src/ota_crypto.h",
                "src/ota_sha256.cpp", "src/ota_sha256.h", "src/main.cpp",
            ],
            "expected": "major"
        },
        {
            "name": "Typed commits never raise an infrastructure-only change",
            "commits": ["fix(ci): repair the build workflow"],
            "files": [".github/workflows/build-and-tag.yml", "scripts/version_manager.py"],
            "expected": "none"
        },
        {
            # Subjects alone would cap this at patch; the footer lives in a body.
            "name": "A BREAKING CHANGE footer leaves the major bump alone",
            "commits": ["fix(ota): change the OTA upload framing", "fix: correct heap reading"],
            "files": [
                "src/ota_manager.cpp", "src/ota_crypto.cpp", "src/ota_crypto.h",
                "src/ota_sha256.cpp", "src/ota_sha256.h", "src/main.cpp",
            ],
            "breaking_footer": True,
            "expected": "major"
        }
    ]
    
    # Run tests
    passed = 0
    total = len(scenarios)
    
    for scenario in scenarios:
        if test_scenario(scenario["name"], scenario["commits"], scenario["files"], scenario["expected"],
                         scenario.get("breaking_footer", False)):
            passed += 1
    
    print(f"\n🎯 Summary")
    print("=" * 9)
    print(f"Tests passed: {passed}/{total}")
    print(f"Tests failed: {total - passed}/{total}")
    
    # The footer is read from commit bodies, which the scenarios above cannot hold.
    footer = vm.VersionManager._BREAKING_FOOTER
    footer_cases = [
        ("Body text.\n\nBREAKING CHANGE: upload framing changed", True),
        ("BREAKING-CHANGE: upload framing changed", True),
        ("A marker (`!` or `BREAKING CHANGE`) leaves the scoring alone", False),
        ("no breaking change: here", False),
    ]
    for body, expected in footer_cases:
        total += 1
        got = bool(footer.search(body))
        print(f"Footer match {body!r}: expected {expected}, got {got}")
        if got == expected:
            passed += 1

    print(f"Tests passed with footer checks: {passed}/{total}")

    if passed == total:
        print("\n🎉 All tests PASSED! The versioning fix is working correctly.")
        return 0
    else:
        print("\n💥 Some tests FAILED! Please check the version manager logic.")
        return 1

if __name__ == "__main__":
    sys.exit(main())