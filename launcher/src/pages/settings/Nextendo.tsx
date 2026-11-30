import { useEffect, useState } from "react";
import { nextendoApi, toAppError } from "../../api";
import { useI18n, type Key } from "../../i18n";
import { ServerSwitch } from "../../servers/ServerMenu";

export function NextendoService() {
  const { t } = useI18n();
  return <section className="page">
    <header className="page-head"><div className="page-head-text">
      <ServerSwitch name="Nextendo" />
      <h1 className="display page-title">Nextendo</h1>
      <p>{t("nx.availability")}</p>
    </div></header>
    <NextendoSection />
  </section>;
}

const errors = ["browser", "busy", "timeout", "expired", "network", "port", "refused", "reply", "storage"];
function errorKey(error: unknown): Key {
  const code = toAppError(error).message;
  return `nx.error.${errors.includes(code) ? code : "reply"}` as Key;
}

type Action = "login" | "verify" | "disconnect";
let pending: { action: Action; result: Promise<string | null> } | undefined;

export function NextendoSection() {
  const { t } = useI18n();
  const [name, setName] = useState<string | null>(null);
  const [busy, setBusy] = useState<Action | "load" | null>("load");
  const [message, setMessage] = useState<Key | null>(null);
  const [error, setError] = useState<Key | null>(null);
  const [canForget, setCanForget] = useState(false);

  async function show(result: Promise<string | null>, action?: Action, active = () => true) {
    setBusy(action ?? "load");
    setMessage(null);
    setError(null);
    try {
      const account = await result;
      if (active()) {
        setName(account);
        setCanForget(false);
        if (action === "verify") setMessage("nx.verified");
      }
    } catch (e) {
      if (active()) {
        const key = errorKey(e);
        setError(key);
        if (key === "nx.error.expired") setName(null);
        if (key === "nx.error.storage") setCanForget(true);
      }
    } finally {
      if (active()) setBusy(null);
    }
  }

  useEffect(() => {
    let active = true;
    void show(pending?.result ?? nextendoApi.status(), pending?.action, () => active);
    return () => { active = false; };
  }, []);

  function run(action: Action) {
    if (pending) return;
    const result = action === "disconnect" ? nextendoApi.disconnect().then(() => null) : nextendoApi[action]();
    pending = { action, result };
    void show(result, action).finally(() => { pending = undefined; });
  }

  return <div className="set-block">
    {name && <p>{t("nx.linked", { name })}</p>}
    <div className="row">
      {name ? <button type="button" className="btn" disabled={!!busy} onClick={() => run("verify")}>{t("nx.verify")}</button>
        : <button type="button" className="btn" disabled={!!busy} onClick={() => run("login")}>{t("nx.login")}</button>}
      {(name || canForget) && <button type="button" className="btn btn-ghost" disabled={!!busy} onClick={() => run("disconnect")}>{t("nx.disconnect")}</button>}
    </div>
    <p role="status" className="hint">{busy === "login" ? t("nx.wait") : busy === "verify" ? t("nx.checking") : message && t(message)}</p>
    {error && <p role="alert">{t(error)}</p>}
  </div>;
}
