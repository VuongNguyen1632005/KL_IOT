const path = require('path');
require('dotenv').config({ path: path.join(__dirname, '..', '.env') });
const { createApp } = require('./app');

const PORT = Number(process.env.PORT || 8080);
const app = createApp();

app.listen(PORT, '0.0.0.0', () => {
  console.log(`[SnapDoor Backend] Listening on http://0.0.0.0:${PORT}`);
  console.log(`[SnapDoor Backend] Demo login: ${process.env.DEMO_USER_EMAIL || 'admin@snapdoor.local'} / ${process.env.DEMO_USER_PASSWORD || 'snapdoor123'}`);
});
