const { _electron } = require("playwright-core");
const fs = require("node:fs/promises"), path = require("node:path"), os = require("node:os"), assert = require("node:assert/strict");

(async () => {
  const { createDocument } = await import("../src/model.mjs");
  const { createSpatialOverlay } = await import("../src/spatial-overlays.mjs");
  const dir = await fs.mkdtemp(path.join(os.tmpdir(), "opengrid-car-save-"));
  const document = createDocument(), profile = document.profiles[0];
  profile.spatialOverlays.items = [{ ...createSpatialOverlay(), name: "Dash", kind: "url", url: "http://127.0.0.1:9/" }];
  await fs.writeFile(path.join(dir, "profiles.json"), JSON.stringify(document));
  const env = { ...process.env, OPENGRIDXR_DATA_DIR: dir, OPENGRIDXR_TEST_MODE: "1" }; delete env.ELECTRON_RUN_AS_NODE;
  const exe = process.env.OPENGRIDXR_TEST_EXE;
  const app = await _electron.launch({ executablePath: exe || require("electron"), args: exe ? [] : [path.resolve(".")], env, timeout: 60000 });
  try {
    const page = await app.firstWindow(); page.setDefaultTimeout(15000);
    const navigation = page.getByRole("navigation", { name: "Main navigation" });
    await navigation.waitFor();
    // Only the active car is simulated. The editor, save handler and store are real.
    await app.evaluate(({ ipcMain }, profileId) => {
      ipcMain.removeHandler("opengrid:overlayStatus");
      ipcMain.handle("opengrid:overlayStatus", () => ({ available: true, running: true, items: [], shortcutErrors: [], profileId, car: { id: "iracing-22", name: "Cup car" } }));
    }, profile.id);
    await navigation.getByRole("button", { name: "Spatial overlays" }).click();
    const horizontal = page.getByRole("spinbutton", { name: "Horizontal position value", exact: true });
    const save = page.getByRole("button", { name: "Save position to Cup car", exact: true });
    const stored = async () => (await page.evaluate(() => window.openGrid.load())).document.profiles[0].spatialOverlays;
    await save.waitFor();
    for (const value of [0.2, 0.3]) {
      await horizontal.fill(String(value)); await horizontal.press("Enter");
      await save.click();
      await page.getByRole("button", { name: "Profile saved", exact: true }).waitFor();
      const saved = await stored(), item = saved.items[0];
      assert.deepEqual(item.carPlacements.map(pose => [pose.carId, pose.x]), [["iracing-22", value]], "one entry holds the latest position");
      assert.equal(item.x, 0, "saving a car leaves the default placement alone");
      assert.deepEqual(saved.carNames, { "iracing-22": "Cup car" });
    }
    await page.getByText("Position saved to Cup car. Your other unsaved changes were saved too.", { exact: true }).waitFor();
    console.log("One press saves the current position to the car and overwrites it next time.");
  } finally {
    await app.evaluate(({ BrowserWindow }) => { for (const win of BrowserWindow.getAllWindows()) win.destroy(); }).catch(() => {});
    await app.close();
    await fs.rm(dir, { recursive: true, force: true });
  }
})().catch(error => { console.error(error); process.exitCode = 1; });
