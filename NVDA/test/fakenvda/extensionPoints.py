class Action:
    def __init__(self): self.h = []
    def register(self, f): self.h.append(f)
    def notify(self, **kw):
        for f in self.h: f(**kw)
