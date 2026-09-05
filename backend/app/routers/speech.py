from fastapi import APIRouter, Depends, UploadFile, File, Form
from app.deps import current_device
from app.models import Device
from app.vendors.fake import FakeVendorEvaluator

router = APIRouter(prefix="/api/v1/speech", tags=["speech"])

def stars_for(score: float) -> int:
    if score >= 90: return 3
    if score >= 70: return 2
    if score >= 50: return 1
    return 0

@router.post("/evaluate")
async def evaluate(audio: UploadFile = File(...), word: str = Form(...),
                   device: Device = Depends(current_device)):
    data = await audio.read()
    try:
        result = FakeVendorEvaluator().evaluate(data, word)
        return {"score": result["score"], "stars": stars_for(result["score"])}
    except Exception:
        return {"score": -1, "stars": 0, "degraded": True}
