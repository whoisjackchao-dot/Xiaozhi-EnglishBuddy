from app.vendors.base import VendorEvaluator

class FakeVendorEvaluator(VendorEvaluator):
    def evaluate(self, audio: bytes, word: str) -> dict:
        return {"score": 0.0 if not audio else 85.0}
