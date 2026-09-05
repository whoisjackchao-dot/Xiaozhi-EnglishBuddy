import uuid

def test_full_device_journey(client, session):
    from app.models import ContentPackage
    session.add(ContentPackage(
        name="pep-grade3-unit1", version=1, sha256="c" * 64,
        payload={"grade": 3, "unit": 1, "words": [
            {"word": "apple", "phonetic": "", "meaning": "苹果", "example": ""}]}))
    session.commit()

    token = client.post("/api/v1/devices/activate",
                        json={"serial": "SNE2E", "bind_code": "PEP2026"}).json()["device_token"]
    h = {"Authorization": f"Bearer {token}"}

    manifest = client.get("/api/v1/content/manifest?since_ver=0", headers=h).json()
    pkg = client.get(f"/api/v1/content/packages/{manifest['packages'][0]['name']}", headers=h).json()
    word = pkg["words"][0]["word"]

    score = client.post("/api/v1/speech/evaluate",
                        files={"audio": ("a.wav", b"data", "audio/wav")},
                        data={"word": word}, headers=h).json()["score"]

    ev = {"event_uuid": str(uuid.uuid4()), "word": word, "score": score, "stars": 2}
    r = client.post("/api/v1/learning/events", json={"events": [ev]}, headers=h).json()
    assert r == {"accepted": 1, "duplicates": 0}

    # score=85 不触发错词本写入
    ww = client.get("/api/v1/learning/wrong-words", headers=h).json()["words"]
    assert ww == []

    s = client.get("/api/v1/learning/summary?days=7", headers=h).json()
    assert s["total"] == 1 and s["avg_score"] == 85.0
