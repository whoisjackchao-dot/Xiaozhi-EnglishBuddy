from pydantic_settings import BaseSettings

class Settings(BaseSettings):
    database_url: str = "sqlite:///./pocket.db"
    bind_code: str = "PEP2026"
    vendor_timeout_s: float = 5.0

settings = Settings()
