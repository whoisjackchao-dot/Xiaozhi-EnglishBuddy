import uuid

def _auth(client, serial="SN400"):
    token = client.post("/api/v1/devices/activate",
                        json={"serial": serial, "bind_code": "PEP2026"}).json()["device_token"]
    return {"Authorization": f"Bearer {token}"}

def _ev(word="apple", score=40.0):
    return {"event_uuid": str(uuid.uuid4()), "word": word, "score": score, "stars": 0}

def test_events_idempotent(client):
    h = _auth(client)
    body = {"events": [_ev()]}
    r1 = client.post("/api/v1/learning/events", json=body, headers=h).json()
    r2 = client.post("/api/v1/learning/events", json=body, headers=h).json()
    assert r1 == {"accepted": 1, "duplicates": 0}
    assert r2 == {"accepted": 0, "duplicates": 1}

def test_wrong_word_added_and_removed(client):
    h = _auth(client)
    for _ in range(3):  # 3 次低分 → 入错词本 wrong_count=3
        client.post("/api/v1/learning/events", json={"events": [_ev(score=30.0)]}, headers=h)
    ww = client.get("/api/v1/learning/wrong-words", headers=h).json()["words"]
    assert ww == [{"word": "apple", "wrong_count": 3}]
    for _ in range(3):  # 3 次高分 streak=3 → 出错词本
        client.post("/api/v1/learning/events", json={"events": [_ev(score=90.0)]}, headers=h)
    ww = client.get("/api/v1/learning/wrong-words", headers=h).json()["words"]
    assert ww == []

def test_same_batch_duplicate_uuid(client, session):
    h = _auth(client)
    dup = _ev(score=70.0)
    body = {"events": [_ev(score=40.0), dup, dup]}
    r = client.post("/api/v1/learning/events", json=body, headers=h)
    assert r.status_code == 200
    assert r.json() == {"accepted": 2, "duplicates": 1}
    from app.models import LearningEvent
    assert session.query(LearningEvent).filter_by(event_uuid=dup["event_uuid"]).count() == 1

def test_midband_score_neutral(client, session):
    h = _auth(client, serial="SN-MID")
    for _ in range(3):
        client.post("/api/v1/learning/events", json={"events": [_ev(score=30.0)]}, headers=h)
    for _ in range(3):  # score=60 介于 50~70，不应累计 streak 也不应出本
        client.post("/api/v1/learning/events", json={"events": [_ev(score=60.0)]}, headers=h)
    ww = client.get("/api/v1/learning/wrong-words", headers=h).json()["words"]
    assert ww == [{"word": "apple", "wrong_count": 3}]

def test_summary(client):
    h = _auth(client)
    client.post("/api/v1/learning/events",
                json={"events": [_ev(score=80.0), _ev(word="dog", score=60.0)]}, headers=h)
    s = client.get("/api/v1/learning/summary?days=7", headers=h).json()
    assert s["total"] == 2
    assert s["avg_score"] == 70.0
    assert s["practiced_words"] == 2
