from abc import ABC, abstractmethod

class VendorEvaluator(ABC):
    @abstractmethod
    def evaluate(self, audio: bytes, word: str) -> dict:
        """返回 {"score": float, ...厂商附加字段}"""
