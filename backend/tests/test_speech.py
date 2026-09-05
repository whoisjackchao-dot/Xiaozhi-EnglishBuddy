from app.routers.speech import stars_for
from app.vendors.fake import FakeVendorEvaluator

def test_stars_mapping():
    assert stars_for(95) == 3
    assert stars_for(90) == 3
    assert stars_for(70) == 2
    assert stars_for(50) == 1
    assert stars_for(49) == 0

def test_fake_vendor():
    assert FakeVendorEvaluator().evaluate(b"x" * 100, "apple")["score"] == 85.0
    assert FakeVendorEvaluator().evaluate(b"", "apple")["score"] == 0.0

def test_evaluate_endpoint(client):
    token = client.post("/api/v1/devices/activate",
                        json={"serial": "SN300", "bind_code": "PEP2026"}).json()["device_token"]
    resp = client.post("/api/v1/speech/evaluate",
                       files={"audio": ("a.wav", b"RIFF-fake-audio", "audio/wav")},
                       data={"word": "apple"},
                       headers={"Authorization": f"Bearer {token}"})
    assert resp.status_code == 200
    assert resp.json() == {"score": 85.0, "stars": 2}

def test_evaluate_degraded_on_vendor_error(client, monkeypatch):
    def boom(self, audio, word):
        raise TimeoutError("vendor down")
    monkeypatch.setattr(FakeVendorEvaluator, "evaluate", boom)
    token = client.post("/api/v1/devices/activate",
                        json={"serial": "SN301", "bind_code": "PEP2026"}).json()["device_token"]
    resp = client.post("/api/v1/speech/evaluate",
                       files={"audio": ("a.wav", b"data", "audio/wav")},
                       data={"word": "apple"},
                       headers={"Authorization": f"Bearer {token}"})
    assert resp.json() == {"score": -1, "stars": 0, "degraded": True}
