import React, { useCallback, useEffect, useRef, useState } from 'react';
import { api } from './api';
import { M3Switch } from './components/Controls';
import {
  IconArrowBack,
  IconAutoEq,
  IconBalance,
  IconBassTuner,
  IconChevronRight,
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

export const App: React.FC = () => {
  const [state, setState] = useState<AppState | null>(null);
  const [curve, setCurve] = useState<CurvePreview | null>(null);
  const [activeModule, setActiveModule] = useState<ModuleId | null>(null);
  const [showSettings, setShowSettings] = useState(false);
  const [showHelp, setShowHelp] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const pendingTimerRef = useRef<number | null>(null);
  const pendingPatchRef = useRef<Partial<DspConfig>>({});

  const refreshCurve = useCallback(async () => {
    try {
      setCurve(await api.getCurvePreview());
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
      <div className="app-viewport">
        <div className="app-shell" style={{ justifyContent: 'center', alignItems: 'center', padding: 24 }}>
          <div style={{ fontSize: 15, color: 'var(--md-on-surface-variant)' }}>
            {error ? `Failed to connect to Undulate: ${error}` : 'Connecting to Undulate...'}
          </div>
        </div>
      </div>
    );
  }

  const { config, device, settings } = state;
  const activeProfile = profilesSummaryName(state);

  const renderCard = (
    id: ModuleId,
    title: string,
    subtitle: string,
    enabled: boolean,
    icon: React.ReactNode,
    onToggle: (next: boolean) => void
  ) => (
    <div key={id} className={`module-card ${enabled ? 'enabled' : ''}`}>
      <button className="module-card-main" onClick={() => setActiveModule(id)}>
        <div className="module-icon">{icon}</div>
        <div className="module-text">
          <div className="module-title">{title}</div>
          <div className="module-subtitle">{subtitle}</div>
        </div>
        <span className="module-chevron">
          <IconChevronRight />
        </span>
      </button>
      <div className="module-divider" />
      <M3Switch checked={enabled} label={`Toggle ${title}`} onChange={onToggle} />
    </div>
  );

  return (
    <div className="app-viewport">
      <div className="app-shell">
        <header className="top-bar">
          <div className="top-bar-left">
            {activeModule && (
              <button className="icon-btn" onClick={() => setActiveModule(null)} aria-label="Back">
                <IconArrowBack />
              </button>
            )}
            <h1 className="top-bar-title">Undulate</h1>
          </div>
          <div className="top-bar-actions">
            {activeModule ? (
              <button
                className="icon-btn"
                title="Reset module to defaults"
                onClick={() => applyConfigPatch(resetPatchForModule(activeModule, config))}
              >
                <IconReset />
              </button>
            ) : (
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
            )}
          </div>
        </header>

        <div className="device-strip">
          <div className="device-info">
            <span className={`device-dot ${config.masterEnabled ? 'active' : ''}`} />
            <span className="device-name">{device.name}</span>
          </div>
          <span className="device-meta">
            {config.masterEnabled ? 'Active' : 'Bypassed'} · {device.windowsVolumeDb.toFixed(0)} dB
          </span>
        </div>

        <main className="scroll-content">
          {error && <div className="banner-error" style={{ marginBottom: 12 }}>{error}</div>}

          {activeModule ? (
            <ModuleDetailView
              moduleId={activeModule}
              state={state}
              curve={curve}
              onPatchConfig={applyConfigPatch}
              onStateUpdate={(next) => {
                setState(next);
                void refreshCurve();
              }}
            />
          ) : (
            <>
              <div className="section-label" style={{ marginTop: 8 }}>Equalization</div>
              <div className="card-stack">
                {renderCard(
                  'autoEq',
                  'AutoEq',
                  activeProfile || 'No model selected',
                  config.autoEq.enabled,
                  <IconAutoEq />,
                  (enabled) => applyConfigPatch({ autoEq: { ...config.autoEq, enabled } })
                )}
                {renderCard(
                  'graphicEq',
                  'Graphic equalizer',
                  BUILTIN_GEQ_PRESETS.find((p) => p.id === config.graphicEq.preset)?.label ?? 'Custom',
                  config.graphicEq.enabled,
                  <IconGraphicEq />,
                  (enabled) => applyConfigPatch({ graphicEq: { ...config.graphicEq, enabled } })
                )}
                {renderCard(
                  'equalLoudness',
                  'Equal loudness',
                  `Threshold ${config.equalLoudness.volumeThresholdDb.toFixed(0)} dB`,
                  config.equalLoudness.enabled,
                  <IconEqualLoudness />,
                  (enabled) => applyConfigPatch({ equalLoudness: { ...config.equalLoudness, enabled } })
                )}
              </div>

              <div className="section-label">Effects</div>
              <div className="card-stack">
                {renderCard(
                  'bassTuner',
                  'Bass tuner',
                  `${config.bassTuner.cutoffHz.toFixed(0)} Hz · ${config.bassTuner.postGainDb >= 0 ? '+' : ''}${config.bassTuner.postGainDb.toFixed(1)} dB`,
                  config.bassTuner.enabled,
                  <IconBassTuner />,
                  (enabled) => applyConfigPatch({ bassTuner: { ...config.bassTuner, enabled } })
                )}
                {renderCard(
                  'virtualizer',
                  'Virtualizer',
                  `Strength ${Math.round(config.virtualizer.strength * 100)}%`,
                  config.virtualizer.enabled,
                  <IconVirtualizer />,
                  (enabled) => applyConfigPatch({ virtualizer: { ...config.virtualizer, enabled } })
                )}
                {renderCard(
                  'reverberation',
                  'Reverberation',
                  REVERB_PRESETS.find((r) => r.id === config.reverberation.preset)?.label ?? 'Small room',
                  config.reverberation.enabled,
                  <IconReverb />,
                  (enabled) => applyConfigPatch({ reverberation: { ...config.reverberation, enabled } })
                )}
              </div>

              <div className="section-label">Gain control</div>
              <div className="card-stack">
                {renderCard(
                  'inputGain',
                  'Input gain',
                  config.inputGain.automatic
                    ? `Auto (${state.telemetry.computedAutoInputGainDb.toFixed(1)} dB)`
                    : `${config.inputGain.manualGainDb.toFixed(1)} dB`,
                  config.inputGain.enabled,
                  <IconInputGain />,
                  (enabled) => applyConfigPatch({ inputGain: { ...config.inputGain, enabled } })
                )}
                {renderCard(
                  'limiter',
                  'Limiter',
                  `Threshold ${config.limiter.thresholdDb.toFixed(0)} dB · ${config.limiter.ratio.toFixed(1)}:1`,
                  config.limiter.enabled,
                  <IconLimiter />,
                  (enabled) => applyConfigPatch({ limiter: { ...config.limiter, enabled } })
                )}
                {renderCard(
                  'channelBalance',
                  'Channel balance',
                  `L ${config.channelBalance.leftGainDb.toFixed(1)} · R ${config.channelBalance.rightGainDb.toFixed(1)} dB`,
                  config.channelBalance.enabled,
                  <IconBalance />,
                  (enabled) => applyConfigPatch({ channelBalance: { ...config.channelBalance, enabled } })
                )}
              </div>
            </>
          )}
        </main>

        <footer className="bottom-bar">
          <button className="icon-btn" title="Settings" onClick={() => setShowSettings(true)}>
            <IconSettings />
          </button>

          <button
            className={`power-fab ${config.masterEnabled ? 'active' : ''}`}
            title={config.masterEnabled ? 'Turn Undulate Off' : 'Turn Undulate On'}
            onClick={() => applyConfigPatch({ masterEnabled: !config.masterEnabled })}
          >
            <IconPower />
          </button>

          <button className="icon-btn" title="Help" onClick={() => setShowHelp(true)}>
            <IconHelp />
          </button>
        </footer>

        {showSettings && (
          <SettingsModal
            state={state}
            onClose={() => setShowSettings(false)}
            onUpdateSettings={handleUpdateSettings}
          />
        )}
        {showHelp && <HelpModal onClose={() => setShowHelp(false)} />}
      </div>
    </div>
  );
};

function profilesSummaryName(state: AppState): string {
  const found = state.profiles.find((p) => p.id === state.device.activeProfileId);
  return found ? found.name : '';
}
