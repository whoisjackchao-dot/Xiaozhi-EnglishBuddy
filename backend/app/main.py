from fastapi import FastAPI

app = FastAPI(title="pocket-tutor-backend")

@app.get("/api/v1/health")
def health():
    return {"status": "ok"}
