"""Conversational loop: inspect → plan → compile → execute → verify → update context."""

from __future__ import annotations

from typing import Any

from agent.compiler import compile_plan
from agent.context import ConversationContext
from agent.planner import plan_utterance
from agent.schemas import UnsupportedIntent
from agent.summary import summarize_project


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

    def say(self, utterance: str) -> dict[str, Any]:
        text = utterance.strip()
        if not text:
            raise AgentError("Utterance is empty.", "INVALID_PLAN")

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
