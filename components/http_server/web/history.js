export const historyTime = (seconds) =>
  seconds ? new Date(seconds * 1000).toLocaleString() : "time unknown";
