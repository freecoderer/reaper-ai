import type { ChatResponse, StatusResponse, Turn } from "./types";

async function parseJson<T>(response: Response): Promise<T> {
  const text = await response.text();
  if (!text) {
    return {} as T;
  }
  return JSON.parse(text) as T;
}

export async function getStatus(): Promise<StatusResponse> {
  const response = await fetch("/api/status");
  return parseJson<StatusResponse>(response);
}

export async function getTurns(): Promise<Turn[]> {
  const response = await fetch("/api/turns");
  const payload = await parseJson<{ turns?: Turn[] }>(response);
  return payload.turns ?? [];
}

export async function postChat(utterance: string): Promise<ChatResponse> {
  return postJson("/api/chat", { utterance });
}

export async function postUndo(): Promise<ChatResponse> {
  return postJson("/api/undo", {});
}

export async function postRedo(): Promise<ChatResponse> {
  return postJson("/api/redo", {});
}

export async function postRetry(): Promise<ChatResponse> {
  return postJson("/api/retry", {});
}

async function postJson(path: string, body: Record<string, unknown>): Promise<ChatResponse> {
  const response = await fetch(path, {
    method: "POST",
    headers: { "Content-Type": "application/json", Accept: "application/json" },
    body: JSON.stringify(body),
  });
  return parseJson<ChatResponse>(response);
}
