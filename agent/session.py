"""In-memory frontend session: one conversation, serialized REAPER access."""

from __future__ import annotations

import sys
import threading
import uuid
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "clients" / "cli"
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
if str(CLI) not in sys.path:
    sys.path.insert(0, str(CLI))

from reaper_cmd import ReaperClient  # noqa: E402

from agent.loop import AgentError, ConversationAgent  # noqa: E402

MAX_TURNS = 100


def _turn_id() -> str:
    return f"turn_{uuid.uuid4().hex[:12]}"


def _error_payload(exc: BaseException) -> dict[str, str]:
    code = getattr(exc, "code", None)
    if not isinstance(code, str) or not code:
        code = "AGENT_ERROR"
    return {"code": code, "message": str(exc)}


def _provider_name(provider: Any) -> str:
    if provider is None:
        return "matcher"
    name = type(provider).__name__
    if name == "MockLlmProvider":
        return "mock"
    if name == "OpenAICompatProvider":
        return "llm"
    return name


class AgentSession:
    """Thread-safe wrapper around ConversationAgent for the local HTTP UI."""

    def __init__(
        self,
        host: str = "127.0.0.1",
        port: int = 19847,
        provider: Any | None = None,
        client: Any | None = None,
        timeout: float = 25.0,
    ) -> None:
        self.host = host
        self.port = port
        self.timeout = timeout
        self.provider = provider
        self._injected = client is not None
        self._client = client
        self.agent: ConversationAgent | None = ConversationAgent(client, provider) if client is not None else None
        self.turns: list[dict[str, Any]] = []
        self.last_utterance: str | None = None
        self.last_error: dict[str, str] | None = None
        self.last_plan: dict[str, Any] | None = None
        self.last_commands: list[dict[str, Any]] = []
        self.last_results: list[dict[str, Any]] = []
        self.executing = False
        self._lock = threading.RLock()
        self._cache: dict[str, Any] = {
            "connected": False,
            "reaper": {"host": host, "port": port},
            "provider": _provider_name(provider),
            "project": None,
            "context": None,
        }

    def close(self) -> None:
        if self._injected:
            return
        client = self._client
        self._client = None
        self.agent = None
        if client is not None and hasattr(client, "close"):
            try:
                client.close()
            except OSError:
                pass

    def _own_client(self) -> Any:
        return ReaperClient(self.host, self.port, timeout=self.timeout)

    def _ensure_agent(self) -> ConversationAgent:
        if self.agent is not None and self._client is not None:
            return self.agent
        if self._injected:
            raise AgentError("Injected REAPER client is missing.", "REAPER_DISCONNECTED")
        self._client = self._own_client()
        self.agent = ConversationAgent(self._client, self.provider)
        return self.agent

    def _drop_live_client(self) -> None:
        if self._injected:
            return
        client = self._client
        self._client = None
        self.agent = None
        if client is not None and hasattr(client, "close"):
            try:
                client.close()
            except OSError:
                pass

    def _refresh_status(self) -> dict[str, Any]:
        try:
            agent = self._ensure_agent()
            ping = agent.ping()
            snapshot = agent.snapshot()
            payload = {
                "connected": True,
                "executing": self.executing,
                "reaper": {"host": self.host, "port": self.port},
                "extension": ping.get("extension") or "reaper_production_os",
                "version": ping.get("version"),
                "provider": _provider_name(self.provider),
                "project": snapshot.get("project"),
                "context": snapshot.get("context"),
                "lastError": self.last_error,
                "lastPlan": self.last_plan,
                "lastCommands": list(self.last_commands),
                "lastResults": list(self.last_results),
                "lastUtterance": self.last_utterance,
            }
            self._cache = dict(payload)
            return payload
        except (AgentError, OSError, ConnectionError, TimeoutError, ValueError) as exc:
            self._drop_live_client()
            payload = {
                "connected": False,
                "executing": self.executing,
                "reaper": {"host": self.host, "port": self.port},
                "provider": _provider_name(self.provider),
                "project": self._cache.get("project"),
                "context": self._cache.get("context"),
                "lastError": self.last_error,
                "lastPlan": self.last_plan,
                "lastCommands": list(self.last_commands),
                "lastResults": list(self.last_results),
                "lastUtterance": self.last_utterance,
                "error": _error_payload(exc) if isinstance(exc, AgentError) else {
                    "code": "REAPER_DISCONNECTED",
                    "message": str(exc),
                },
            }
            self._cache = {**self._cache, "connected": False}
            return payload

    def status(self) -> dict[str, Any]:
        if not self._lock.acquire(timeout=0.05):
            cached = dict(self._cache)
            cached["executing"] = True
            cached["connected"] = bool(cached.get("connected"))
            return cached
        try:
            return self._refresh_status()
        finally:
            self._lock.release()

    def history(self) -> dict[str, Any]:
        with self._lock:
            return {"turns": list(self.turns)}

    def _append_turn(self, turn: dict[str, Any]) -> None:
        self.turns.append(turn)
        if len(self.turns) > MAX_TURNS:
            self.turns = self.turns[-MAX_TURNS:]

    def _record_success(self, payload: dict[str, Any], utterance: str) -> dict[str, Any]:
        self.last_error = None
        self.last_plan = payload.get("plan")
        self.last_commands = list(payload.get("commands") or [])
        self.last_results = list(payload.get("results") or [])
        assistant = {
            "id": _turn_id(),
            "role": "assistant",
            "status": "ok",
            "utterance": utterance,
            "plan": payload.get("plan"),
            "commands": payload.get("commands"),
            "results": payload.get("results"),
            "project": payload.get("project"),
            "context": payload.get("context"),
            "error": None,
        }
        self._append_turn(assistant)
        if isinstance(payload.get("project"), dict):
            self._cache["project"] = payload["project"]
            self._cache["connected"] = True
        if isinstance(payload.get("context"), dict):
            self._cache["context"] = payload["context"]
        return {
            "success": True,
            "utterance": utterance,
            "plan": payload.get("plan"),
            "commands": payload.get("commands") or [],
            "results": payload.get("results") or [],
            "project": payload.get("project"),
            "context": payload.get("context"),
            "executionStatus": "ok",
            "error": None,
            "turn": assistant,
        }

    def _record_failure(self, utterance: str, exc: BaseException) -> dict[str, Any]:
        error = _error_payload(exc)
        self.last_error = error
        assistant = {
            "id": _turn_id(),
            "role": "assistant",
            "status": "error",
            "utterance": utterance,
            "plan": self.last_plan,
            "commands": list(self.last_commands),
            "results": [],
            "project": self._cache.get("project"),
            "context": self._cache.get("context"),
            "error": error,
        }
        self._append_turn(assistant)
        return {
            "success": False,
            "utterance": utterance,
            "plan": self.last_plan,
            "commands": list(self.last_commands),
            "results": [],
            "project": self._cache.get("project"),
            "context": self._cache.get("context"),
            "executionStatus": "error",
            "error": error,
            "turn": assistant,
        }

    def chat(self, utterance: str) -> dict[str, Any]:
        text = utterance.strip()
        if not text:
            raise AgentError("Utterance is empty.", "INVALID_PLAN")
        with self._lock:
            self.last_utterance = text
            self._append_turn({"id": _turn_id(), "role": "user", "status": "ok", "utterance": text})
            self.executing = True
            try:
                agent = self._ensure_agent()
                payload = agent.say(text)
                return self._record_success(payload, text)
            except AgentError as exc:
                if exc.code == "REAPER_DISCONNECTED":
                    self._drop_live_client()
                return self._record_failure(text, exc)
            except (OSError, ConnectionError, TimeoutError, ValueError) as exc:
                self._drop_live_client()
                return self._record_failure(
                    text,
                    AgentError(f"REAPER connection failed: {exc}", "REAPER_DISCONNECTED"),
                )
            finally:
                self.executing = False

    def undo(self) -> dict[str, Any]:
        return self._history_action("Undo", "run_undo")

    def redo(self) -> dict[str, Any]:
        return self._history_action("Redo", "run_redo")

    def _history_action(self, utterance: str, method_name: str) -> dict[str, Any]:
        with self._lock:
            self.last_utterance = utterance
            self._append_turn({"id": _turn_id(), "role": "user", "status": "ok", "utterance": utterance})
            self.executing = True
            try:
                agent = self._ensure_agent()
                payload = getattr(agent, method_name)()
                return self._record_success(payload, utterance)
            except AgentError as exc:
                if exc.code == "REAPER_DISCONNECTED":
                    self._drop_live_client()
                return self._record_failure(utterance, exc)
            except (OSError, ConnectionError, TimeoutError, ValueError) as exc:
                self._drop_live_client()
                return self._record_failure(
                    utterance,
                    AgentError(f"REAPER connection failed: {exc}", "REAPER_DISCONNECTED"),
                )
            finally:
                self.executing = False

    def retry(self) -> dict[str, Any]:
        with self._lock:
            utterance = self.last_utterance
        if not utterance:
            raise AgentError("Nothing to retry.", "NOTHING_TO_RETRY")
        if utterance in {"Undo", "Redo"}:
            return self.undo() if utterance == "Undo" else self.redo()
        return self.chat(utterance)
