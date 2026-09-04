from fastapi import FastAPI

from app.routers.devices import ota_router, router as devices_router

app = FastAPI(title="pocket-tutor-backend")
app.include_router(devices_router)
app.include_router(ota_router)

@app.get("/api/v1/health")
def health():
    return {"status": "ok"}
