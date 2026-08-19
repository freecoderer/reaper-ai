"""Conversational loop: inspect → plan → compile → execute → verify → update context."""

from __future__ import annotations

import time
from typing import Any

from agent.advisor import (
    advise_snapshot,
    match_advisor_question,
    match_apply_advice_utterance,
    match_capture_version_utterance,
    match_restore_version_utterance,
)
from agent.apply_advice import apply_advice
from agent.compiler import compile_plan
from agent.context import ConversationContext
from agent.planner import plan_utterance
from agent.schemas import UnsupportedIntent
from agent.summary import summarize_project
from agent.versions import capture_version, restore_version
from agent.workflow import compile_workflow, compile_workflow_commands, match_workflow_utterance, run_workflow
from agent.observe import record_observation
from agent.reliability import check_reaper_status, match_check_reaper_utterance


class AgentError(RuntimeError):
    def __init__(self, message: str, code: str = "AGENT_ERROR", payload: Any | None = None) -> None:
        super().__init__(message)
        self.code = code
        self.payload = payload


class ConversationAgent:
    def __init__(self, client: Any, provider: Any | None = None) -> None:
        self.client = client
        self.provider = provider
        self.context = ConversationContext()
        self.last_advice: dict[str, Any] | None = None

    def _request(self, command_type: str, parameters: dict[str, Any] | None = None) -> dict[str, Any]:
        try:
            return self.client.request(command_type, parameters)
        except (OSError, ConnectionError, TimeoutError) as exc:
            raise AgentError(
                f"REAPER connection failed: {exc}",
                "REAPER_DISCONNECTED",
            ) from exc

    def _require(self, command_type: str, parameters: dict[str, Any] | None = None) -> dict[str, Any]:
        response = self._request(command_type, parameters)
        if not response.get("success"):
            error = response.get("error") or {}
            raise AgentError(
                error.get("message") or f"{command_type} failed",
                error.get("code") or "REAPER_ERROR",
                response,
            )
        result = response.get("result")
        return result if isinstance(result, dict) else {}

    def _inspect(self) -> dict[str, Any]:
        state = self._require("get_project_state")
        self.context.prune(state)
        return state

    def _execute(self, commands: list[dict[str, Any]], utterance: str) -> list[dict[str, Any]]:
        if not commands:
            raise AgentError("Planner produced no commands.", "INVALID_PLAN")

        types = [str(command.get("type")) for command in commands]
        if "undo" in types or "redo" in types:
            if len(commands) != 1:
                raise AgentError("undo/redo cannot be mixed with other commands.", "INVALID_PLAN")
            result = self._require(types[0])
            return [result]

        if len(commands) == 1:
            command = commands[0]
            result = self._require(command["type"], command.get("parameters"))
            return [result]
        if len(commands) > 32:
            raise AgentError("Production plan exceeds execute_transaction's 32-command cap.", "INVALID_PLAN")

        nested = []
        for command in commands:
            item: dict[str, Any] = {"type": command["type"]}
            if command.get("parameters") is not None:
                item["parameters"] = command["parameters"]
            nested.append(item)
        instruction = utterance.strip()[:512] or "Agent plan"
        result = self._require(
            "execute_transaction",
            {"instruction": instruction, "commands": nested},
        )
        flattened = [result]
        for nested_result in result.get("results") or []:
            if isinstance(nested_result, dict) and isinstance(nested_result.get("result"), dict):
                flattened.append(nested_result["result"])
        return flattened

    def _inspect_advice(self) -> dict[str, Any]:
        try:
            state = self._require("get_project_snapshot", {"attachAnalysis": True})
        except AgentError:
            return self._inspect()
        self.context.prune(state)
        return state

    def say(self, utterance: str) -> dict[str, Any]:
        started = time.perf_counter()
        text = utterance.strip()
        try:
            result = self._say(text)
        except AgentError as exc:
            record_observation(
                utterance=text,
                tool="conversation_agent",
                error={"code": exc.code, "message": str(exc)},
                latency_ms=round((time.perf_counter() - started) * 1000, 2),
                mutated=False,
                read_only=True,
            )
            raise
        verified = result.get("verified") if isinstance(result.get("verified"), dict) else {}
        result["observation"] = record_observation(
            utterance=text,
            tool="conversation_agent",
            plan=result.get("plan"),
            commands=result.get("commands") if isinstance(result.get("commands"), list) else [],
            verification=verified.get("verification") if isinstance(verified.get("verification"), dict) else None,
            latency_ms=round((time.perf_counter() - started) * 1000, 2),
            mutated=bool(verified.get("mutated")),
            read_only=not bool(verified.get("mutated")),
            error=result.get("error") if isinstance(result.get("error"), dict) else None,
        )
        return result

    def _say(self, text: str) -> dict[str, Any]:
        if not text:
            raise AgentError("Utterance is empty.", "INVALID_PLAN")

        if match_check_reaper_utterance(text):
            payload = check_reaper_status(self._request)
            return {
                "utterance": text,
                "plan": {"plan": "Check REAPER connectivity.", "intents": []},
                "commands": [],
                "results": [payload],
                "connected": payload.get("connected"),
                "context": self.context.snapshot(),
                "project": {},
                "verified": {
                    "mutated": False,
                    "connected": payload.get("connected"),
                    "version": payload.get("version"),
                },
                "error": payload.get("error"),
            }

        kind = match_workflow_utterance(text)
        if kind:
            state = self._inspect_advice()
            try:
                if kind == "inspect":
                    payload = compile_workflow(state)
                    payload["commands"] = compile_workflow_commands(payload, state)
                    payload["applied"] = False
                    payload["readOnly"] = True
                    payload["mutated"] = False
                else:
                    payload = run_workflow(state, self._request, dry_run=False)
            except UnsupportedIntent as exc:
                raise AgentError(str(exc), getattr(exc, "code", "UNSUPPORTED_INTENT")) from exc
            verified = self._inspect()
            self.context.prune(verified)
            verification = payload.get("verification") if isinstance(payload.get("verification"), dict) else {}
            return {
                "utterance": text,
                "workflow": payload,
                "plan": payload.get("plan") or {"plan": "Production workflow.", "intents": []},
                "commands": payload.get("commands") or [],
                "results": [payload],
                "context": self.context.snapshot(),
                "project": summarize_project(verified),
                "verified": {
                    "tempo": verified.get("tempo"),
                    "trackCount": len(verified.get("tracks") or []),
                    "mutated": bool(payload.get("applied")),
                    "verification": verification,
                    "ready": payload.get("ready"),
                },
            }

        from prototype.parse import match_prototype_utterance
        from prototype.engine import PrototypeError, run_prototype

        if match_prototype_utterance(text):
            import sys

            def progress(message: str) -> None:
                print(message, file=sys.stderr, flush=True)

            try:
                payload = run_prototype(text, self._request, progress=progress)
            except PrototypeError as exc:
                raise AgentError(str(exc), "PROTOTYPE", exc.payload) from exc
            verified = self._inspect()
            self.context.prune(verified)
            return {
                "utterance": text,
                "plan": {"plan": "Prototype audible melody.", "intents": []},
                "commands": [],
                "results": [payload],
                "prototype": payload,
                "context": self.context.snapshot(),
                "project": summarize_project(verified),
                "verified": {
                    "tempo": verified.get("tempo"),
                    "trackCount": len(verified.get("tracks") or []),
                    "mutated": True,
                    "noteCount": payload.get("noteCount"),
                    "instrument": payload.get("instrument"),
                },
            }

        capture_name = match_capture_version_utterance(text)
        if capture_name is not None:
            state = self._inspect_advice()
            try:
                record = capture_version(state, name=capture_name or None)
            except ValueError as exc:
                raise AgentError(str(exc), "INVALID_PLAN") from exc
            return {
                "utterance": text,
                "plan": {"plan": f"Capture version {record.get('name')}.", "intents": []},
                "commands": [],
                "results": [record],
                "version": record,
                "context": self.context.snapshot(),
                "project": summarize_project(state),
                "verified": {
                    "tempo": state.get("tempo"),
                    "trackCount": len(state.get("tracks") or []),
                    "mutated": False,
                },
            }

        restore_name = match_restore_version_utterance(text)
        if restore_name:
            state = self._inspect_advice()
            try:
                payload = restore_version(state, restore_name, self._request)
            except ValueError as exc:
                raise AgentError(str(exc), "INVALID_PLAN") from exc
            verified = self._inspect()
            self.context.prune(verified)
            return {
                "utterance": text,
                "plan": {"plan": f"Restore version {restore_name}.", "intents": []},
                "commands": payload.get("commands") or [],
                "results": [payload],
                "version": payload.get("version"),
                "context": self.context.snapshot(),
                "project": summarize_project(verified),
                "verified": {
                    "tempo": verified.get("tempo"),
                    "trackCount": len(verified.get("tracks") or []),
                    "mutated": bool(payload.get("applied")),
                },
            }

        if match_apply_advice_utterance(text):
            if not self.last_advice:
                raise AgentError(
                    "No pending advice to apply. Ask for analysis first.",
                    "INVALID_PLAN",
                )
            state = self._inspect_advice()
            try:
                payload = apply_advice(
                    self._request,
                    advice=self.last_advice,
                    snapshot=state,
                )
            except UnsupportedIntent as exc:
                raise AgentError(str(exc), getattr(exc, "code", "UNSUPPORTED_INTENT")) from exc
            verified = self._inspect()
            self.context.prune(verified)
            verification = payload.get("verification") if isinstance(payload.get("verification"), dict) else {}
            return {
                "utterance": text,
                "advice": self.last_advice,
                "plan": payload.get("plan") or {"plan": "Apply advisor suggestion.", "intents": []},
                "commands": payload.get("commands") or [],
                "results": [payload],
                "context": self.context.snapshot(),
                "project": summarize_project(verified),
                "verified": {
                    "tempo": verified.get("tempo"),
                    "trackCount": len(verified.get("tracks") or []),
                    "mutated": bool(verification.get("changed")),
                    "verification": verification,
                },
            }

        if match_advisor_question(text):
            state = self._inspect_advice()
            report = advise_snapshot(state, question=text)
            self.last_advice = report.to_dict()
            verified = self._inspect()
            return {
                "utterance": text,
                "advice": self.last_advice,
                "plan": {"plan": "Read-only advisor. No mutation.", "intents": []},
                "commands": [],
                "results": [self.last_advice],
                "context": self.context.snapshot(),
                "project": summarize_project(verified),
                "verified": {
                    "tempo": verified.get("tempo"),
                    "trackCount": len(verified.get("tracks") or []),
                    "mutated": False,
                },
            }

        state = self._inspect()
        try:
            plan = plan_utterance(text, self.context, state, self.provider)
            commands = compile_plan(plan, self.context, state)
        except UnsupportedIntent as exc:
            raise AgentError(str(exc), getattr(exc, "code", "UNSUPPORTED_INTENT")) from exc

        self.context.remember_instruction(text)
        results = self._execute(commands, text)
        verified = self._inspect()
        for result in results:
            self.context.apply_result(result)
        self.context.prune(verified)

        project = summarize_project(verified)
        return {
            "utterance": text,
            "plan": plan.to_dict(),
            "commands": commands,
            "results": results,
            "context": self.context.snapshot(),
            "project": project,
            "verified": {
                "tempo": verified.get("tempo"),
                "trackCount": len(verified.get("tracks") or []),
            },
        }

    def ping(self) -> dict[str, Any]:
        return self._require("ping")

    def snapshot(self) -> dict[str, Any]:
        state = self._inspect()
        return {
            "project": summarize_project(state),
            "context": self.context.snapshot(),
        }

    def run_undo(self) -> dict[str, Any]:
        return self._run_history_command("undo")

    def run_redo(self) -> dict[str, Any]:
        return self._run_history_command("redo")

    def _run_history_command(self, command_type: str) -> dict[str, Any]:
        result = self._require(command_type)
        verified = self._inspect()
        self.context.prune(verified)
        intent_type = "Undo" if command_type == "undo" else "Redo"
        label = "Undo the last change." if command_type == "undo" else "Redo the last undone change."
        return {
            "utterance": intent_type,
            "plan": {"plan": label, "intents": [{"type": intent_type}]},
            "commands": [{"type": command_type}],
            "results": [result],
            "context": self.context.snapshot(),
            "project": summarize_project(verified),
            "verified": {
                "tempo": verified.get("tempo"),
                "trackCount": len(verified.get("tracks") or []),
            },
        }
