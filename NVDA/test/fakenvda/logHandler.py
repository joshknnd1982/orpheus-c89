import sys
class _L:
    def debugWarning(self, m, exc_info=False): print("WARN", m, file=sys.stderr)
    def error(self, m, exc_info=False):
        import traceback; print("ERROR", m, file=sys.stderr); traceback.print_exc()
log = _L()
