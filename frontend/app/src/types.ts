export type ErrorPayload = {
  code: string;
  message: string;
};

export type TrackSummary = {
  id?: string;
  name: string;
  volume?: number;
  pan?: number;
  mute?: boolean;
  solo?: boolean;
  itemCount: number;
};

export type SectionSummary = {
  id?: string;
  name: string;
  type: string;
  startBar?: number;
  lengthBars?: number;
};

export type ProjectSummary = {
  tempo?: number;
  timeSignature?: string;
  lengthSeconds?: number;
  transport?: { playing?: boolean; paused?: boolean; recording?: boolean };
  trackCount: number;
  tracks: TrackSummary[];
  sections: SectionSummary[];
};

export type ProductionPlan = {
  plan?: string;
  intents?: Array<{ type: string; [key: string]: unknown }>;
};

export type Turn = {
  id?: string;
  role: "user" | "assistant" | "system";
  status?: "ok" | "error";
  utterance?: string;
  plan?: ProductionPlan | null;
  commands?: unknown[];
  results?: unknown[];
  project?: ProjectSummary;
  error?: ErrorPayload | null;
};

export type StatusResponse = {
  success?: boolean;
  connected: boolean;
  executing?: boolean;
  extension?: string;
  version?: string;
  provider?: string;
  project?: ProjectSummary | null;
  lastError?: ErrorPayload | null;
  lastPlan?: ProductionPlan | null;
  lastCommands?: unknown[];
  lastResults?: unknown[];
  lastUtterance?: string | null;
  error?: ErrorPayload;
};

export type ChatResponse = {
  success: boolean;
  utterance?: string;
  plan?: ProductionPlan | null;
  commands?: unknown[];
  results?: unknown[];
  project?: ProjectSummary | null;
  executionStatus?: string;
  error?: ErrorPayload | null;
  turn?: Turn;
};
