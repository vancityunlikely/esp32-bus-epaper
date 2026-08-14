"""Permit ESP-IDF's optional process-tree probe in the restricted build sandbox."""

try:
    import psutil

    _original_parent = psutil.Process.parent

    def _sandbox_parent(process):
        try:
            return _original_parent(process)
        except PermissionError:
            return None

    psutil.Process.parent = _sandbox_parent
except ImportError:
    pass
