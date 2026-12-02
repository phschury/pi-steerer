(() => {
  let note = document.querySelector('[data-cpu-temperature]');
  if (!note) {
    const graphic = document.querySelector('#TopMenu img[src*="name=Diagnostic%20Panel"]');
    if (!graphic) return;

    const menuItem = document.createElement('div');
    Object.assign(menuItem.style, {
      position: graphic.style.position,
      left: graphic.style.left,
      top: graphic.style.top,
      zIndex: graphic.style.zIndex,
      textAlign: 'center',
    });
    graphic.replaceWith(menuItem);
    Object.assign(graphic.style, { position: 'static', display: 'block' });
    menuItem.appendChild(graphic);

    note = document.createElement('span');
    Object.assign(note.style, {
      display: 'block',
      marginTop: '3px',
      font: '12px Arial',
      whiteSpace: 'nowrap',
    });
    note.textContent = 'CPU Temp: —';
    menuItem.appendChild(note);
  }

  async function updateCpuTemperature() {
    try {
      const response = await fetch('/webserver/cpu-temperature');
      if (!response.ok) throw new Error('Temperature unavailable');
      const { temperatureC } = await response.json();
      if (!Number.isFinite(temperatureC)) throw new Error('Invalid temperature');
      note.textContent = 'CPU Temp: ' + temperatureC.toFixed(1) + '°C';
    } catch {
      note.textContent = 'CPU Temp: unavailable';
    } finally {
      setTimeout(updateCpuTemperature, 60000);
    }
  }
  void updateCpuTemperature();
})();
