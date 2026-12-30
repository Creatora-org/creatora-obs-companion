// Cactbot raidboss user.js — requires Creatora Companion Source Recording.
// Match these settings to OBS WebSocket. Replace the old recording triggers.
(() => {
  const url = "ws://127.0.0.1:4445/";
  const password = "";
  const actionUrl = "https://ff14.akurosiakamo.de/extras/json/xivapi_data/Action.json";
  let socket;
  let ready = false;
  let sequence = 0;
  const pending = [];

  async function digest(value) {
    const hash = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(value));
    return btoa(String.fromCharCode(...new Uint8Array(hash)));
  }

  function flush() {
    while (ready && socket?.readyState === 1 && pending.length)
      socket.send(pending.shift());
  }

  function request(requestType, requestData = {}) {
    if (!socket || socket.readyState > 1) {
      ready = false;
      const ws = socket = new WebSocket(url);
      ws.addEventListener("message", async ({ data }) => {
        if (ws !== socket) return;
        const { op, d } = JSON.parse(data);
        if (op === 0) {
          const identify = { rpcVersion: 1, eventSubscriptions: 0 };
          if (d.authentication) {
            const { salt, challenge } = d.authentication;
            identify.authentication = await digest(await digest(password + salt) + challenge);
          }
          if (ws.readyState === 1) ws.send(JSON.stringify({ op: 1, d: identify }));
        } else if (op === 2) {
          ready = true;
          flush();
        } else if (op === 7) {
          const result = d.responseData?.responseData;
          if (!d.requestStatus?.result || result?.error || result?.success === false || result?.created === false)
            console.error("Creatora", d.requestId, result?.error || d.requestStatus);
        }
      });
      ws.addEventListener("close", ({ code, reason }) => {
        if (ws !== socket) return;
        ready = false;
        pending.length = 0;
        console.warn("OBS WebSocket closed", code, reason);
      });
    }
    pending.push(JSON.stringify({
      op: 6,
      d: {
        requestType: "CallVendorRequest",
        requestId: requestType + "_" + ++sequence,
        requestData: { vendorName: "creatora-companion", requestType, requestData },
      },
    }));
    flush();
  }

  let actions;
  function loadActions() {
    if (!actions) {
      actions = fetch(actionUrl, { cache: "no-cache" })
        .then(response => {
          if (!response.ok) throw new Error("Action.json HTTP " + response.status);
          return response.json();
        })
        .catch(error => {
          actions = undefined;
          console.error("Failed to load Action.json", error);
        });
    }
    return actions;
  }
  loadActions();

  const mapUrl = "https://ff14.akurosiakamo.de/extras/json/xivapi_data/TerritoryType.json";
  let zone = { folder: "unknown" };
  let maps;
  function loadMaps() {
    if (!maps) {
      maps = fetch(mapUrl, { cache: "no-cache" })
        .then(response => {
          if (!response.ok) throw new Error("TerritoryType.json HTTP " + response.status);
          return response.json();
        })
        .catch(error => {
          maps = undefined;
          console.error("Failed to load TerritoryType.json", error);
        });
    }
    return maps;
  }
  loadMaps();

  function folderName(name) {
    return (name || "unknown").replace(/[<>:"/\s\\|?*\x00-\x1f]/g, "_").replace(/\.+$/, "_");
  }

  function storeZone(matches) {
    const current = zone = { folder: folderName(matches.name) };
    loadMaps().then(table => {
      const entry = table?.[parseInt(matches.id, 16)];
      current.folder = folderName(entry?.ContentFinderCondition?.Name_de || entry?.PlaceName?.Name_de || matches.name);
    });
  }

  function startPull(data) {
    const party = data?.party?.partyNames_ || [];
    const group = party.includes("Koko Hirai") ? "Koko" : party.includes("Nana Mejyna") ? "Biino" : "Solo";
    session++;
    request("StartRecord", { subfolder: zone.folder, filenamePrefix: group + "_FFXIV_" });
  }

  let session = 0;
  async function setActionNameAsChapter(matches) {
    const current = session;
    const table = await loadActions();
    if (session !== current) return;
    const chapterName = table?.[parseInt(matches.id, 16)]?.Name_de || matches.ability || matches.id;
    request("CreateRecordChapter", { chapterName });
  }


  Options.Triggers.push(
    {
      zoneId: ZoneId.MatchAll,
      triggers: [
        {
          id: 'OBSChapter_MatchAll',
          type: "StartsUsing",
          netRegex: { id: "1D5A", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
        {
          id: 'OBS_StoreZone',
          type: 'ChangeZone',
          netRegex: { capture: true },
          run: (_data, matches) => storeZone(matches),
        },
        {
          id: 'Start Recording',
          type: 'Countdown',
          netRegex: { result: '00', capture: true },
          condition: (_data, matches) => matches.name !== "Ieni Telara",
          run: startPull,
        },
        {
          id: 'Stop Recording',
          type: 'CountdownCancel',
          netRegex: { capture: true },
          condition: (_data, matches) => matches.name !== "Ieni Telara",
          run: (_data, matches) => {
            session++;
            request("StopRecord");
          },
        },
        {
          id: 'Wipe Recording',
          type: 'ActorControl',
          netRegex: { command: ['40000003','40000005'] },
          run: (_data) => {
            session++;
            request("StopRecord");
          },
        },
      ],
    },
    {
      zoneId: ZoneId.AacHeavyweightM1Savage,
      triggers: [
        {
          id: 'OBSChapter_AacHeavyweightM1Savage1',
          type: "StartsUsing",
          netRegex: { id: ["B332","B34C","B34E","B34F","B350","B351","B366","B36D","B36E","B36F","B370","B371","B372","B373","B374","B377","B378","B379","B37A","B37B","B37C","B37D","B37E","B37F","B380","B383","B384","B391","B392","B395","B396","B39C","B39D","B39E","B39F","B3A0","B3A1","B3A5","B3A7","B883"], source: "Vamp Fatale", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
        {
          id: 'OBSChapter_AacHeavyweightM1Savage2',
          type: "StartsUsing",
          netRegex: { id: ["B368","B369","B36A","B367"], source: "Coffinmaker", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
        {
          id: 'OBSChapter_AacHeavyweightM1Savage3',
          type: "StartsUsing",
          netRegex: { id: [ "B3A8", "B3A9", "B3AA", "B3AB", "B375"], source: "Vampette Fatale", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
        {
          id: 'OBSChapter_AacHeavyweightM1Savage4',
          type: "StartsUsing",
          netRegex: { id: ['B38B'], source: "Fatal Flail", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
      ],
    },
    {
      zoneId: ZoneId.AacHeavyweightM2Savage,
      triggers: [
        {
          id: 'OBSChapter_AacHeavyweightM2Savage1',
          type: "StartsUsing",
          netRegex: { id: ["ADC6","B579","B57D","B597","B5B1","B5B7","B5B9","B5CB","B5CC","B5CD","B5CE","B5CF","B5D0","B5D3","B5D7","B5D8","B5DD","B5DE","B5DF","B5E0","B5E1","B5E2","B5E3","B5E4","B5F2","B5F6","B891","B91E"], source: "Deep Blue", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
        {
          id: 'OBSChapter_AacHeavyweightM2Savage2',
          type: "StartsUsing",
          netRegex: { id: ["B381","B578","B57A","B580","B5AE","B5B0","B5B6","B5B8","B5BB","B5BC","B5BD","B5BE","B5BF","B5C0","B5C1","B5C2","B5C4","B5C5","B5C7","B5C9","B5CA","B5D9","B5E6","B5E8","B5EF","B5FC","B897","B899","B91D","B91F","B920","B921"], source: "Red Hot", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
        {
          id: 'OBSChapter_AacHeavyweightM2Savage3',
          type: "StartsUsing",
          netRegex: { id: ["ADC7","B5EC","B5EB"], source: "Watery Grave", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
        {
          id: 'OBSChapter_AacHeavyweightM2Savage4',
          type: "StartsUsing",
          netRegex: { id: ["B5A4","B5DC","B7CA"], source: "The Xtremes", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
      ],
    },
    {
      zoneId: ZoneId.AacHeavyweightM3Savage,
      triggers: [
        {
          id: 'OBSChapter_AacHeavyweightM3Savage',
          type: "StartsUsing",
          netRegex: { id: ["B404","B406","B40B","B40C","B40F","B410","B412","B413","B414","B415","B416","B417","B418","B419","B41A","B41B","B41C","B41D","B41F","B420","B421","B422","B423","B424","B425","B427","B428","B42A","B42B","B42C","B42E","B42F","B430","B432","B433","B434","B436","B43A","B43B","B43C","B43D","B43F","B440","B441","B442","B443","B444","B447","B448","B449","B44A","B44B","B44C","B44D","B44E","B44F","B450","B451","B452","B453","B454","B456","B457","B459","B45A","B45B","B45C","B45D","B45E","B45F","B460","B462","B463","B543","B544","B545","B7BB","B7BC","B7BD","B7BE","B7EA","B7ED","B7EE","BA90"], source: "The Tyrant", capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
      ],
    },
    {
      zoneId: ZoneId.AacHeavyweightM4Savage,
      triggers: [
        {
          id: 'OBSChapter_AacHeavyweightM4Savage',
          type: "StartsUsing",
          netRegex: { id: ["ADC9","B2C7","B46C","B46E","B472","B479","B495","B496","B498","B49A","B49B","B49D","B49E","B49F","B4A0","B4A1","B4A4","B4A5","B4A7","B4A8","B4AA","B4AB","B4AC","B4AE","B4AF","B4B0","B4B6","B4B8","B4B9","B4BA","B4BB","B4BC","B4C1","B4C2","B4C3","B4C6","B4CB","B4CC","B4CD","B4CE","B4CF","B4D0","B4D1","B4D2","B4D4","B4D5","B4D6","B4D7","B4D8","B4D9","B4DC","B4E0","B4E1","B4E2","B4E4","B4E5","B4E7","B4EA","B4EB","B4EC","B4F2","B4F3","B4F4","B4F6","B4F7","B4F8","B4FA","B4FB","B4FE","B500","B501","B502","B503","B504","B505","B506","B507","B509","B516","B518","B51C","B520","B521","B522","B523","B524","B525","B526","B527","B528","B529","B52B","B52C","B52D","B52E","B52F","B530","B533","B537","B538","B539","B53A","B53B","B7C4","B7C5","B923","B9B9","B9BC","B9C3","B9C4","B9C6","B9C7","B9D9","B9DB","BB9C","BBE2","BBE3","BE09","BE5D","BE95","BEBD","BEBE","BEBF","BEC0"], source: 'Lindwurm', capture: true },
          run: (_data, matches) => { setActionNameAsChapter(matches); },
        },
      ],
    },
  );
  console.info("[Creatora] Cactbot recording triggers loaded (Companion only)");
})();
