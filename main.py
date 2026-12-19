"""Compatibility entry point for the native C++/Qt application."""
from scripts.run_cpp import main

if __name__ == "__main__":
    raise SystemExit(main())
