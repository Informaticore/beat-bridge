# Contributing to BeatBridge

Thanks for your interest in contributing.

## Workflow

1. Create a feature branch from `main`.
2. Keep changes focused and atomic.
3. Run checks before opening a PR:
   - Firmware build: `./.venv/Scripts/pio.exe run`
   - UI syntax check: `./.venv/Scripts/python.exe -m py_compile tools/ui/app.py`
4. Open a Pull Request with a clear description and testing notes.

## Commit style

- Use clear, short commit messages.
- Prefer scope prefixes like:
  - `firmware:`
  - `ui:`
  - `docs:`
  - `chore:`

## Coding guidelines

- Keep firmware changes deterministic and low-latency.
- Preserve existing behavior unless intentionally changed.
- For UI changes, prioritize clarity and compact layout.

## Reporting issues

Please include:

- OS and Python version
- Teensy model and connection details
- Steps to reproduce
- Expected vs actual behavior
- Relevant logs/screenshots
