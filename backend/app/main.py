from fastapi import FastAPI

from app.routers.devices import ota_router, router as devices_router
from app.routers.content import router as content_router
from app.routers.speech import router as speech_router
from app.routers.learning import router as learning_router

app = FastAPI(title="pocket-tutor-backend")
app.include_router(devices_router)
app.include_router(ota_router)
app.include_router(content_router)
app.include_router(speech_router)
app.include_router(learning_router)

@app.get("/api/v1/health")
def health():
    return {"status": "ok"}
