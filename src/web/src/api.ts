import type { AppSettings, AppState, AudioEndpointItem, AutoEqSearchEntry, CurvePreview, DspConfig } from './types';

async function jsonFetch<T>(url: string, init?: RequestInit): Promise<T> {
  const res = await fetch(url, {
    ...init,
    headers: {
      'Content-Type': 'application/json',
      ...(init?.headers ?? {})
    }
  });
  const data = await res.json();
  if (!res.ok) {
    throw new Error((data as { error?: string }).error || `Request failed (${res.status})`);
  }
  return data as T;
}

export const api = {
  getState: () => jsonFetch<AppState>('/api/state'),
  getDevices: () => jsonFetch<{ devices: AudioEndpointItem[] }>('/api/devices'),
  setDefaultDevice: (deviceId: string, deviceName: string) =>
    jsonFetch<AppState>('/api/device/set-default', {
      method: 'POST',
      body: JSON.stringify({ deviceId, deviceName })
    }),
  getCurvePreview: () => jsonFetch<CurvePreview>('/api/curve-preview'),
  updateConfig: (partial: Partial<DspConfig>) =>
    jsonFetch<AppState>('/api/config', { method: 'POST', body: JSON.stringify(partial) }),
  selectProfile: (profileId: string) =>
    jsonFetch<AppState>('/api/device/select-profile', {
      method: 'POST',
      body: JSON.stringify({ profileId })
    }),
  importProfile: (name: string, text: string) =>
    jsonFetch<AppState>('/api/profiles/import', {
      method: 'POST',
      body: JSON.stringify({ name, text })
    }),
  deleteProfile: (id: string) =>
    jsonFetch<AppState>(`/api/profiles/${encodeURIComponent(id)}`, { method: 'DELETE' }),
  searchAutoEq: (query: string, limit = 40) =>
    jsonFetch<{ totalIndexed: number; results: AutoEqSearchEntry[] }>(
      `/api/autoeq/search?q=${encodeURIComponent(query)}&limit=${limit}`
    ),
  selectAutoEq: (id: string) =>
    jsonFetch<AppState>('/api/autoeq/select', {
      method: 'POST',
      body: JSON.stringify({ id })
    }),
  saveGeqPreset: (name: string, bandsDb: number[]) =>
    jsonFetch<AppState>('/api/geq-presets', {
      method: 'POST',
      body: JSON.stringify({ name, bandsDb })
    }),
  deleteGeqPreset: (name: string) =>
    jsonFetch<AppState>(`/api/geq-presets/${encodeURIComponent(name)}`, { method: 'DELETE' }),
  updateSettings: (partial: Partial<AppSettings>) =>
    jsonFetch<AppState>('/api/settings', {
      method: 'POST',
      body: JSON.stringify(partial)
    })
};
