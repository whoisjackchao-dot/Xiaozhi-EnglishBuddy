import pytest
from sqlalchemy.exc import IntegrityError
from app.models import Device, LearningEvent, WrongWordEntry

def test_device_unique_serial(session):
    session.add(Device(serial="SN001", token="tok1"))
    session.commit()
    session.add(Device(serial="SN001", token="tok2"))
    with pytest.raises(IntegrityError):
        session.commit()
    session.rollback()

def test_learning_event_uuid_dedup(session):
    d = Device(serial="SN010", token="tok10")
    session.add(d); session.commit()
    session.add(LearningEvent(event_uuid="u1", device_id=d.id, word="apple", score=88.0, stars=2))
    session.commit()
    session.add(LearningEvent(event_uuid="u1", device_id=d.id, word="apple", score=88.0, stars=2))
    with pytest.raises(IntegrityError):
        session.commit()
    session.rollback()

def test_learning_event_uuid_scoped_per_device(session):
    d1 = Device(serial="SN012", token="tok12")
    d2 = Device(serial="SN013", token="tok13")
    session.add_all([d1, d2])
    session.commit()
    session.add(LearningEvent(event_uuid="shared", device_id=d1.id, word="apple", score=88.0, stars=2))
    session.add(LearningEvent(event_uuid="shared", device_id=d2.id, word="apple", score=88.0, stars=2))
    session.commit()  # 两台设备可各自使用同一 event_uuid
    session.add(LearningEvent(event_uuid="shared", device_id=d1.id, word="apple", score=88.0, stars=2))
    with pytest.raises(IntegrityError):
        session.commit()
    session.rollback()


def test_wrong_word_unique_per_device_word(session):
    d = Device(serial="SN011", token="tok11")
    session.add(d); session.commit()
    session.add(WrongWordEntry(device_id=d.id, word="apple", wrong_count=1, streak=0))
    session.commit()
    session.add(WrongWordEntry(device_id=d.id, word="apple", wrong_count=1, streak=0))
    with pytest.raises(IntegrityError):
        session.commit()
    session.rollback()
