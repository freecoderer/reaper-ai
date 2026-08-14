"""Structured conversational context. Project state remains the source of truth."""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any


@dataclass
class ConversationContext:
    last_track_id: str | None = None
    last_item_id: str | None = None
    last_section_id: str | None = None
    last_created_ids: list[str] = field(default_factory=list)
    last_modified_ids: list[str] = field(default_factory=list)
    last_transaction_id: str | None = None
    last_instruction: str | None = None

    def snapshot(self) -> dict[str, Any]:
        return {
            "lastTrackId": self.last_track_id,
            "lastItemId": self.last_item_id,
            "lastSectionId": self.last_section_id,
            "lastCreatedIds": list(self.last_created_ids[-16:]),
            "lastModifiedIds": list(self.last_modified_ids[-16:]),
            "lastTransactionId": self.last_transaction_id,
            "lastInstruction": self.last_instruction,
        }

    def remember_instruction(self, utterance: str) -> None:
        self.last_instruction = utterance

    def apply_result(self, result: dict[str, Any]) -> None:
        if not isinstance(result, dict):
            return
        track_id = result.get("trackId")
        if isinstance(track_id, str) and track_id.startswith("track_"):
            self.last_track_id = track_id
            self.last_created_ids.append(track_id)
            self.last_modified_ids.append(track_id)
        item_id = result.get("itemId")
        if isinstance(item_id, str) and item_id.startswith("item_"):
            self.last_item_id = item_id
            self.last_created_ids.append(item_id)
            self.last_modified_ids.append(item_id)
        source_item = result.get("sourceItemId")
        if isinstance(source_item, str) and source_item.startswith("item_"):
            self.last_item_id = source_item
        copied_section = result.get("copiedSectionId")
        section_id = result.get("sectionId")
        source_section = result.get("sourceSectionId")
        if isinstance(copied_section, str) and copied_section.startswith("section_"):
            self.last_section_id = copied_section
            self.last_created_ids.append(copied_section)
            self.last_modified_ids.append(copied_section)
        elif isinstance(section_id, str) and section_id.startswith("section_"):
            self.last_section_id = section_id
            self.last_created_ids.append(section_id)
            self.last_modified_ids.append(section_id)
        if isinstance(source_section, str) and source_section.startswith("section_"):
            self.last_modified_ids.append(source_section)
        txn = result.get("transactionId")
        if isinstance(txn, str) and txn.startswith("txn_"):
            self.last_transaction_id = txn
        for key in ("affectedIds",):
            ids = result.get(key)
            if isinstance(ids, list):
                for item in ids:
                    if isinstance(item, str):
                        self.last_modified_ids.append(item)

    def prune(self, project_state: dict[str, Any]) -> None:
        track_ids = {track.get("id") for track in project_state.get("tracks") or []}
        item_ids: set[str] = set()
        for track in project_state.get("tracks") or []:
            for item in track.get("items") or []:
                item_id = item.get("id")
                if isinstance(item_id, str):
                    item_ids.add(item_id)
        if self.last_track_id not in track_ids:
            self.last_track_id = None
        if self.last_item_id not in item_ids:
            self.last_item_id = None
        section_ids = {
            section.get("id") for section in project_state.get("sections") or [] if isinstance(section.get("id"), str)
        }
        if self.last_section_id not in section_ids:
            self.last_section_id = None
        valid = track_ids | item_ids | section_ids
        self.last_created_ids = [item for item in self.last_created_ids if item in valid][-16:]
        self.last_modified_ids = [item for item in self.last_modified_ids if item in valid][-16:]
