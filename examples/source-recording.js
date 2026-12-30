// Load after defining window.obsRequest. Call the returned function to restore native requests.
window.useCreatoraRecording = function useCreatoraRecording() {
  const original = window.obsRequest;
  if (typeof original !== "function") throw new Error("Define window.obsRequest first.");
  const recording = new Set(["StartRecord", "StopRecord", "CreateRecordChapter"]);
  async function route(type, data, ...rest) {
    const reply = await original.call(this, "CallVendorRequest", {
      vendorName: "creatora-companion",
      requestType: type,
      requestData: data ?? {}
    }, ...rest);
    const result = reply?.responseData ?? reply;
    if (result?.error) throw new Error(result.error);
    return result;
  }
  function wrapped(type, ...args) {
    if (!recording.has(type)) return original.call(this, type, ...args);
    return route.call(this, type, ...args);
  }
  window.obsRequest = wrapped;
  return () => {
    if (window.obsRequest === wrapped) window.obsRequest = original;
  };
};
