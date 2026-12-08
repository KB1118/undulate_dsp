import React, { useCallback, useEffect, useRef, useState } from 'react';
import { api } from './api';
import { M3Switch } from './components/Controls';
import { FrequencyGraph } from './components/FrequencyGraph';
import {
  IconAutoEq,
  IconBalance,
  IconBassTuner,
  IconEqualLoudness,
  IconGraphicEq,
  IconHelp,
  IconInputGain,
  IconLimiter,
  IconMoon,
  IconPower,
  IconReset,
  IconReverb,
  IconSettings,
  IconSun,
  IconVirtualizer
} from './components/Icons';
import { HelpModal, SettingsModal } from './components/Modals';
import { ModuleDetailView } from './components/ModuleViews';
import {
  AppSettings,
  AppState,
  AudioEndpointItem,
  BUILTIN_GEQ_PRESETS,
  CurvePreview,
  DspConfig,
  ModuleId,
  REVERB_PRESETS
} from './types';

function resetPatchForModule(id: ModuleId, current: DspConfig): Partial<DspConfig> {
  switch (id) {
    case 'autoEq':
      return { autoEq: { ...current.autoEq, strength: 1.0 } };
    case 'graphicEq':
      return { graphicEq: { ...current.graphicEq, preset: 'flat', bandsDb: new Array(9).fill(0) } };
    case 'equalLoudness':
      return { equalLoudness: { ...current.equalLoudness, volumeThresholdDb: -20, strength: 1.0 } };
    case 'bassTuner':
      return { bassTuner: { ...current.bassTuner, type: 'natural', cutoffHz: 60, postGainDb: 0 } };
    case 'virtualizer':
      return { virtualizer: { ...current.virtualizer, strength: 0 } };
    case 'reverberation':
      return { reverberation: { ...current.reverberation, preset: 'small_room' } };
    case 'inputGain':
      return { inputGain: { ...current.inputGain, automatic: true, manualGainDb: 0 } };
    case 'limiter':
      return { limiter: { ...current.limiter, attackMs: 1, releaseMs: 60, ratio: 10, thresholdDb: -2, postGainDb: 0 } };
    case 'channelBalance':
      return { channelBalance: { ...current.channelBalance, leftGainDb: 0, rightGainDb: 0 } };
  }
}

const MODULE_LABELS: Record<ModuleId, string> = {
  autoEq: 'AutoEq',
  graphicEq: 'Graphic equalizer',
  equalLoudness: 'Equal loudness',
  bassTuner: 'Bass tuner',
  virtualizer: 'Virtualizer',
  reverberation: 'Reverberation',
  inputGain: 'Input gain',
  limiter: 'Limiter',
  channelBalance: 'Channel balance'
};

export const App: React.FC = () => {
  const [state, setState] = useState<AppState | null>(null);
  const [devices, setDevices] = useState<AudioEndpointItem[]>([]);
  const [curve, setCurve] = useState<CurvePreview | null>(null);
  const [selectedModule, setSelectedModule] = useState<ModuleId>('autoEq');
  const [showSettings, setShowSettings] = useState(false);
  const [showHelp, setShowHelp] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const pendingTimerRef = useRef<number | null>(null);
  const pendingPatchRef = useRef<Partial<DspConfig>>({});

  const refreshCurve = useCallback(async () => {
    try {
      const [c, d] = await Promise.all([api.getCurvePreview(), api.getDevices()]);
      setCurve(c);
      setDevices(d.devices);
    } catch {
      // ignore transient
    }
  }, []);

  useEffect(() => {
    void (async () => {
      try {
        const s = await api.getState();
        setState(s);
        await refreshCurve();
      } catch (err) {
        setError((err as Error).message);
      }
    })();
  }, [refreshCurve]);

  useEffect(() => {
    let ws: WebSocket | null = null;
    let reconnectTimer: number | null = null;
    let disposed = false;

    const connect = () => {
      if (disposed) return;
      const proto = window.location.protocol === 'https:' ? 'wss:' : 'ws:';
      ws = new WebSocket(`${proto}//${window.location.host}/ws`);
      ws.onmessage = (ev) => {
        try {
          const msg = JSON.parse(ev.data as string) as { type: string; payload: AppState };
          if (msg.type === 'state' && msg.payload) {
            setState(msg.payload);
            void refreshCurve();
          }
        } catch {
          // ignore malformed ws frame
        }
      };
      ws.onclose = () => {
        if (!disposed) {
          reconnectTimer = window.setTimeout(connect, 1500);
        }
      };
    };

    connect();
    return () => {
      disposed = true;
      if (reconnectTimer) clearTimeout(reconnectTimer);
      ws?.close();
    };
  }, [refreshCurve]);

  useEffect(() => {
    const theme = state?.settings.themeMode ?? 'dark';
    document.documentElement.setAttribute('data-theme', theme);
  }, [state?.settings.themeMode]);

  const applyConfigPatch = useCallback(
    (partial: Partial<DspConfig>) => {
      setState((prev) => (prev ? { ...prev, config: { ...prev.config, ...partial } } : prev));
      pendingPatchRef.current = { ...pendingPatchRef.current, ...partial };

      if (pendingTimerRef.current !== null) {
        window.clearTimeout(pendingTimerRef.current);
      }
      pendingTimerRef.current = window.setTimeout(async () => {
        const toSend = pendingPatchRef.current;
        pendingPatchRef.current = {};
        pendingTimerRef.current = null;
        try {
          const next = await api.updateConfig(toSend);
          setState(next);
          await refreshCurve();
        } catch (err) {
          setError((err as Error).message);
        }
      }, 35);
    },
    [refreshCurve]
  );

  const handleUpdateSettings = async (partial: Partial<AppSettings>) => {
    const next = await api.updateSettings(partial);
    setState(next);
  };

  if (!state) {
    return (
      <div style={{ minHeight: '100vh', display: 'grid', placeItems: 'center', color: 'var(--md-on-surface-variant)' }}>
        {error ? `Failed to connect to Undulate: ${error}` : 'Connecting to Undulate...'}
      </div>
    );
  }

  const { config, device, settings, telemetry } = state;
  const activeProfileName = state.profiles.find((p) => p.id === device.activeProfileId)?.name ?? '';

  const renderRailItem = (
    id: ModuleId,
    title: string,
    subtitle: string,
    enabled: boolean,
    icon: React.ReactNode,
    onToggle: (next: boolean) => void
  ) => (
    <div key={id} className={`rail-item ${enabled ? 'enabled' : ''} ${selectedModule === id ? 'selected' : ''}`}>
      <button className="rail-item-main" onClick={() => setSelectedModule(id)}>
        <div className="rail-icon">{icon}</div>
        <div style={{ minWidth: 0, flex: 1 }}>
          <div className="rail-item-title">{title}</div>
          <div className="rail-item-sub">{subtitle}</div>
        </div>
      </button>
      <M3Switch checked={enabled} label={`Toggle ${title}`} onChange={onToggle} />
    </div>
  );

  return (
    <div className="workspace-shell">
      <aside className="nav-rail">
        <div className="rail-header">
          <div className="brand-group">
            <div className="brand-mark">
              <IconAutoEq size={20} />
            </div>
            <span className="brand-title">Undulate</span>
          </div>
          <div className="rail-controls-row">
            <button
              className="icon-btn"
              title={settings.themeMode === 'dark' ? 'Switch to Light mode' : 'Switch to Dark mode'}
              onClick={() =>
                void handleUpdateSettings({
                  themeMode: settings.themeMode === 'dark' ? 'light' : 'dark'
                })
              }
            >
              {settings.themeMode === 'dark' ? <IconSun /> : <IconMoon />}
            </button>
          </div>
        </div>

        <div className="master-card">
          <div className="master-row">
            <div>
              <div style={{ fontSize: 13, fontWeight: 600 }}>Audio Engine</div>
              <div style={{ fontSize: 11.5, color: 'var(--md-on-surface-variant)' }}>
                {telemetry.apoActive ? 'APO active' : config.masterEnabled ? 'Ready (awaiting stream)' : 'Bypassed'}
              </div>
            </div>
            <button
              className={`power-pill ${config.masterEnabled ? 'active' : ''}`}
              onClick={() => applyConfigPatch({ masterEnabled: !config.masterEnabled })}
            >
              <IconPower size={16} />
              {config.masterEnabled ? 'On' : 'Off'}
            </button>
          </div>

          <div className="device-badge">
            <span className={`device-dot ${config.masterEnabled ? 'active' : ''}`} />
            <div style={{ minWidth: 0, flex: 1 }}>
              {devices.length > 0 ? (
                <select
                  className="device-select"
                  aria-label="Output audio device"
                  value={device.id}
                  onChange={async (e) => {
                    const chosen = devices.find((d) => d.id === e.target.value);
                    if (!chosen) return;
                    try {
                      const next = await api.setDefaultDevice(chosen.id, chosen.name);
                      setState(next);
                      await refreshCurve();
                    } catch (err) {
                      setError((err as Error).message);
                    }
                  }}
                >
                  {!devices.some((d) => d.id === device.id) && (
                    <option value={device.id}>{device.name}</option>
                  )}
                  {devices.map((d) => (
                    <option key={d.id} value={d.id}>
                      {d.name}
                    </option>
                  ))}
                </select>
              ) : (
                <div className="device-name">{device.name}</div>
              )}
              <div className="device-meta">
                Volume {device.windowsVolumeDb.toFixed(0)} dB · {telemetry.sampleRate} Hz
              </div>
            </div>
          </div>
        </div>

        <div className="rail-scroll">
          <div className="section-label">Equalization</div>
          <div className="rail-nav-list">
            {renderRailItem(
              'autoEq',
              'AutoEq',
              activeProfileName || 'No model selected',
              config.autoEq.enabled,
              <IconAutoEq size={18} />,
              (enabled) => applyConfigPatch({ autoEq: { ...config.autoEq, enabled } })
            )}
            {renderRailItem(
              'graphicEq',
              'Graphic equalizer',
              BUILTIN_GEQ_PRESETS.find((p) => p.id === config.graphicEq.preset)?.label ?? 'Custom',
              config.graphicEq.enabled,
              <IconGraphicEq size={18} />,
              (enabled) => applyConfigPatch({ graphicEq: { ...config.graphicEq, enabled } })
            )}
            {renderRailItem(
              'equalLoudness',
              'Equal loudness',
              `Threshold ${config.equalLoudness.volumeThresholdDb.toFixed(0)} dB`,
              config.equalLoudness.enabled,
              <IconEqualLoudness size={18} />,
              (enabled) => applyConfigPatch({ equalLoudness: { ...config.equalLoudness, enabled } })
            )}
          </div>

          <div className="section-label">Effects</div>
          <div className="rail-nav-list">
            {renderRailItem(
              'bassTuner',
              'Bass tuner',
              `${config.bassTuner.cutoffHz.toFixed(0)} Hz · ${config.bassTuner.postGainDb >= 0 ? '+' : ''}${config.bassTuner.postGainDb.toFixed(1)} dB`,
              config.bassTuner.enabled,
              <IconBassTuner size={18} />,
              (enabled) => applyConfigPatch({ bassTuner: { ...config.bassTuner, enabled } })
            )}
            {renderRailItem(
              'virtualizer',
              'Virtualizer',
              `Strength ${Math.round(config.virtualizer.strength * 100)}%`,
              config.virtualizer.enabled,
              <IconVirtualizer size={18} />,
              (enabled) => applyConfigPatch({ virtualizer: { ...config.virtualizer, enabled } })
            )}
            {renderRailItem(
              'reverberation',
              'Reverberation',
              REVERB_PRESETS.find((r) => r.id === config.reverberation.preset)?.label ?? 'Small room',
              config.reverberation.enabled,
              <IconReverb size={18} />,
              (enabled) => applyConfigPatch({ reverberation: { ...config.reverberation, enabled } })
            )}
          </div>

          <div className="section-label">Gain control</div>
          <div className="rail-nav-list">
            {renderRailItem(
              'inputGain',
              'Input gain',
              config.inputGain.automatic
                ? `Auto (${telemetry.computedAutoInputGainDb.toFixed(1)} dB)`
                : `${config.inputGain.manualGainDb.toFixed(1)} dB`,
              config.inputGain.enabled,
              <IconInputGain size={18} />,
              (enabled) => applyConfigPatch({ inputGain: { ...config.inputGain, enabled } })
            )}
            {renderRailItem(
              'limiter',
              'Limiter',
              `${config.limiter.thresholdDb.toFixed(0)} dB · ${config.limiter.ratio.toFixed(1)}:1`,
              config.limiter.enabled,
              <IconLimiter size={18} />,
              (enabled) => applyConfigPatch({ limiter: { ...config.limiter, enabled } })
            )}
            {renderRailItem(
              'channelBalance',
              'Channel balance',
              `L ${config.channelBalance.leftGainDb.toFixed(1)} · R ${config.channelBalance.rightGainDb.toFixed(1)}`,
              config.channelBalance.enabled,
              <IconBalance size={18} />,
              (enabled) => applyConfigPatch({ channelBalance: { ...config.channelBalance, enabled } })
            )}
          </div>
        </div>

        <div className="rail-footer">
          <button className="m3-btn tonal" style={{ flex: 1 }} onClick={() => setShowSettings(true)}>
            <IconSettings size={17} />
            Settings
          </button>
          <button className="icon-btn" title="Help" onClick={() => setShowHelp(true)}>
            <IconHelp size={20} />
          </button>
        </div>
      </aside>

      <section className="main-pane">
        <header className="main-topbar">
          <div>
            <h1 className="main-heading">{MODULE_LABELS[selectedModule]}</h1>
            <div className="main-subheading">
              Profile for <strong>{device.name}</strong>
              {activeProfileName ? ` · ${activeProfileName}` : ''}
            </div>
          </div>
          <button
            className="m3-btn tonal"
            onClick={() => applyConfigPatch(resetPatchForModule(selectedModule, config))}
          >
            <IconReset size={16} />
            Reset {MODULE_LABELS[selectedModule]}
          </button>
        </header>

        <div className="main-scroll">
          <div className="workspace-grid">
            {error && <div className="banner-error">{error}</div>}

            <ModuleDetailView
              moduleId={selectedModule}
              state={state}
              curve={curve}
              onPatchConfig={applyConfigPatch}
              onStateUpdate={(next) => {
                setState(next);
                void refreshCurve();
              }}
            />

            <div className="m3-card">
              <div className="m3-card-header">
                <div>
                  <div className="m3-card-title">Combined EQ Response</div>
                  <div className="m3-card-subtitle">
                    Net frequency shaping across AutoEq, Graphic Equalizer, and Equal Loudness
                  </div>
                </div>
                <span style={{ fontSize: 12.5, fontWeight: 600, color: 'var(--md-primary)' }}>
                  Auto headroom: {telemetry.computedAutoInputGainDb.toFixed(1)} dB
                </span>
              </div>
              <FrequencyGraph
                frequencies={curve?.frequencies ?? []}
                valuesDb={curve?.combinedDb ?? []}
                yMin={-20}
                yMax={15}
                yTicks={[15, 10, 5, 0, -5, -10, -15, -20]}
                height={185}
              />
            </div>

            <div className="telemetry-strip">
              <div className="telemetry-pill">
                <div className="telemetry-k">Sample rate</div>
                <div className="telemetry-v">{telemetry.sampleRate} Hz</div>
              </div>
              <div className="telemetry-pill">
                <div className="telemetry-k">Buffer size</div>
                <div className="telemetry-v">{config.bufferSize} samples</div>
              </div>
              <div className="telemetry-pill">
                <div className="telemetry-k">Input / Output peak</div>
                <div className="telemetry-v">
                  {telemetry.inputPeakDb <= -119 ? '-∞' : telemetry.inputPeakDb.toFixed(1)} /{' '}
                  {telemetry.outputPeakDb <= -119 ? '-∞' : telemetry.outputPeakDb.toFixed(1)} dB
                </div>
              </div>
              <div className="telemetry-pill">
                <div className="telemetry-k">Limiter reduction</div>
                <div className="telemetry-v">{telemetry.limiterGainReductionDb.toFixed(1)} dB</div>
              </div>
            </div>
          </div>
        </div>
      </section>

      {showSettings && (
        <SettingsModal
          state={state}
          onClose={() => setShowSettings(false)}
          onUpdateSettings={handleUpdateSettings}
        />
      )}
      {showHelp && <HelpModal onClose={() => setShowHelp(false)} />}
    </div>
  );
};
