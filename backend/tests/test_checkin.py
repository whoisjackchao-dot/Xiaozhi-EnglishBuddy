def _activate(client, serial, mac=None):
    body = {"serial": serial, "bind_code": "PEP2026"}
    if mac: body["mac"] = mac
    return client.post("/api/v1/devices/activate", json=body)

def test_activate_with_mac(client):
    assert _activate(client, "SN500", mac="AA:BB:CC:DD:EE:01").status_code == 200

def test_checkin_idempotent(client, session):
    _activate(client, "SN501", mac="AA:BB:CC:DD:EE:02")
    r1 = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:02"}).json()
    r2 = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:02"}).json()
    assert r1["checked"] is True and r1["already"] is False and r1["streak"] == 1
    assert r2["already"] is True and r2["streak"] == 1

def test_checkin_unknown_mac(client):
    assert client.post("/api/v1/learning/checkin", json={"mac": "00:00:00:00:00:00"}).status_code == 404

def test_checkin_status_and_streak(client, session):
    from datetime import timedelta
    from app.models import Device, Checkin
    from app.services.checkin import today_in_beijing
    _activate(client, "SN502", mac="AA:BB:CC:DD:EE:03")
    d = session.query(Device).filter_by(mac="AA:BB:CC:DD:EE:03").one()
    today = today_in_beijing()
    session.add(Checkin(device_id=d.id, date=today - timedelta(days=1)))
    session.commit()
    s = client.get("/api/v1/learning/checkin/status", params={"mac": "AA:BB:CC:DD:EE:03"}).json()
    assert s["total"] == 1 and s["today_checked"] is False
    r = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:03"}).json()
    assert r["streak"] == 2  # 昨天有打卡，今天打卡连续 2 天

def test_checkin_uses_beijing_date_at_utc_boundary(client, session, monkeypatch):
    # UTC 2026-12-30 16:30 = 北京时间 2026-12-31 00:30（跨日边界）。
    from datetime import datetime, timezone
    from app.models import Checkin
    from app.services import checkin as svc

    fixed = datetime(2026, 12, 30, 16, 30, tzinfo=timezone.utc)
    monkeypatch.setattr(svc, "_now_utc", lambda: fixed, raising=False)
    _activate(client, "SN-TZ-1", mac="AA:BB:CC:DD:EE:11")
    r = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:11"}).json()
    assert r["checked"] is True and r["streak"] == 1
    row = session.query(Checkin).one()
    assert row.date.isoformat() == "2026-12-31"


def test_checkin_beijing_midnight_streak(client, session, monkeypatch):
    from datetime import datetime, timezone
    from app.services import checkin as svc

    seq = iter([
        datetime(2026, 12, 30, 15, 59, tzinfo=timezone.utc),  # 北京 12-30 23:59
        datetime(2026, 12, 30, 16, 1, tzinfo=timezone.utc),   # 北京 12-31 00:01
    ])
    monkeypatch.setattr(svc, "_now_utc", lambda: next(seq), raising=False)
    _activate(client, "SN-TZ-2", mac="AA:BB:CC:DD:EE:12")
    r1 = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:12"}).json()
    r2 = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:12"}).json()
    assert r1["already"] is False and r2["already"] is False
    assert r2["streak"] == 2


def test_checkin_streak_breaks_on_gap(client, session):
    # 今天/昨天都无打卡时 streak 不起算；缺卡中断后 streak 只数到今天
    from datetime import timedelta
    from app.models import Device, Checkin
    from app.services.checkin import today_in_beijing
    _activate(client, "SN503", mac="AA:BB:CC:DD:EE:04")
    d = session.query(Device).filter_by(mac="AA:BB:CC:DD:EE:04").one()
    session.add(Checkin(device_id=d.id, date=today_in_beijing() - timedelta(days=3)))
    session.commit()
    s = client.get("/api/v1/learning/checkin/status", params={"mac": "AA:BB:CC:DD:EE:04"}).json()
    assert s["streak"] == 0  # 今天和昨天都没打卡，streak 不起算
    r = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:04"}).json()
    assert r["streak"] == 1  # 昨天缺卡，连续中断，只有今天
