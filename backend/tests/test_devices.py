def _activate(client, serial="SN100"):
    return client.post("/api/v1/devices/activate",
                       json={"serial": serial, "bind_code": "PEP2026"})

def test_activate_returns_token(client):
    resp = _activate(client)
    assert resp.status_code == 200
    assert len(resp.json()["device_token"]) >= 32

def test_activate_repeats_same_token(client):
    t1 = _activate(client).json()["device_token"]
    t2 = _activate(client).json()["device_token"]
    assert t1 == t2

def test_activate_wrong_bind_code(client):
    resp = client.post("/api/v1/devices/activate",
                       json={"serial": "SN100", "bind_code": "WRONG"})
    assert resp.status_code == 403

def test_current_device_auth(client):
    token = _activate(client).json()["device_token"]
    ok = client.get("/api/v1/ota/check?fw_ver=1.0.0",
                    headers={"Authorization": f"Bearer {token}"})
    assert ok.status_code == 200 and ok.json()["url"] is None
    bad = client.get("/api/v1/ota/check?fw_ver=1.0.0",
                     headers={"Authorization": "Bearer nope"})
    assert bad.status_code == 401
