from app.models import ContentPackage

def _seed(session):
    session.add(ContentPackage(
        name="pep-grade3-unit1", version=2, sha256="a" * 64,
        payload={"grade": 3, "unit": 1, "words": [
            {"word": "apple", "phonetic": "/ˈæpl/", "meaning": "苹果", "example": "I like apples."}
        ]}))
    session.add(ContentPackage(name="pep-grade3-unit2", version=1, sha256="b" * 64,
                               payload={"grade": 3, "unit": 2, "words": []}))
    session.commit()

def _auth(client, serial="SN200"):
    token = client.post("/api/v1/devices/activate",
                        json={"serial": serial, "bind_code": "PEP2026"}).json()["device_token"]
    return {"Authorization": f"Bearer {token}"}

def test_manifest_filters_by_version(client, session):
    _seed(session)
    h = _auth(client)
    resp = client.get("/api/v1/content/manifest?since_ver=1", headers=h)
    assert resp.status_code == 200
    body = resp.json()
    assert [p["name"] for p in body["packages"]] == ["pep-grade3-unit1"]  # version=1 的包不大于 since_ver=1
    assert body["latest_version"] == 2

def test_package_payload(client, session):
    _seed(session)
    h = _auth(client)
    resp = client.get("/api/v1/content/packages/pep-grade3-unit1", headers=h)
    assert resp.json()["words"][0]["word"] == "apple"
    assert client.get("/api/v1/content/packages/nope", headers=h).status_code == 404
