function doGet() {
  const calendarId = 'primary';
  const optionalArgs = {
    timeMin: (new Date()).toISOString(),
    showDeleted: false,
    singleEvents: true,
    maxResults: 8,
    orderBy: 'startTime'
  };

  try {
    const response = Calendar.Events.list(calendarId, optionalArgs);
    const events = response.items || [];
    const clientTimezone = Session.getScriptTimeZone(); // Get the script's timezone for client-side alignment
    const currentDate = new Date();
    const currentDateInTimezone = new Date(Utilities.formatDate(currentDate, clientTimezone, "yyyy-MM-dd'T'HH:mm:ss"));
    const todayLocalDate = formatLocalDate(currentDate, clientTimezone);
    const tomorrowLocalDate = formatLocalDate(addDays(currentDate, 1), clientTimezone);
    const todayEvents = [];
    const tomorrowEvents = [];
    const startOfTomorrow = startOfDay(addDays(currentDate, 1));
    const startOfDayAfter = startOfDay(addDays(currentDate, 2));

    const currentHour = currentDateInTimezone.getHours();
    const currentDay = currentDateInTimezone.getDay(); // 0 = Sunday, 6 = Saturday
    const isOffpeak = currentHour < 8 || currentHour >= 18 || currentDay === 0 || currentDay === 6; // Before 8 AM, from 6 PM, or weekend


    events.forEach(event => {
      const start = new Date(event.start.dateTime || event.start.date);
      const end = new Date(event.end?.dateTime || event.end?.date || start);
      const startLocal = Utilities.formatDate(start, clientTimezone, "HH:mm");
      const endLocal = Utilities.formatDate(end, clientTimezone, "HH:mm");
      const isAllDay = !event.start.dateTime;

      // The API only returns events that haven't ended yet, so anything starting before
      // tomorrow is happening today (including meetings that began yesterday and run past midnight)
      if (start < startOfTomorrow && !isAllDay) {
        todayEvents.push({
          summary: event.summary || 'No title',
          start: startLocal,
          end: endLocal,
          status: getConfirmationStatus(event),
          isActive: currentDateInTimezone >= start && currentDateInTimezone < end
        });
      } else if (start < startOfDayAfter && !isAllDay) {
        tomorrowEvents.push({
          summary: event.summary || 'No title',
          start: startLocal,
          end: endLocal,
          status: getConfirmationStatus(event),
          isAllDay: isAllDay,
          isActive: currentDateInTimezone >= start && currentDateInTimezone < end
        });
      }
    });

    const dayEvent = events.find(event => !event.start.dateTime);
    const result = {
      dayEvent: dayEvent ? {
        summary: dayEvent.summary || 'No title',
        status: getConfirmationStatus(dayEvent)
      } : undefined,
      activeEvent: todayEvents.find(event => event.isActive),
      today: {
        label: todayLocalDate,
        events: todayEvents
      },
      tomorrow: {
        label: tomorrowLocalDate,
        events: tomorrowEvents
      },
      isOffpeak
    };

    const hash = Utilities.computeDigest(Utilities.DigestAlgorithm.MD5, JSON.stringify(result))
      .map(byte => (byte + 256).toString(16).slice(-2))
      .join('');

    // Kept out of the hash: it changes on every request
    const responseObject = {
      ...result,
      hash: hash,
      sleepSeconds: getSleepSeconds(currentDate, isOffpeak, events)
    };

    return ContentService.createTextOutput(JSON.stringify(responseObject))
      .setMimeType(ContentService.MimeType.JSON);
  } catch (err) {
    const errorResult = {
      status: 'error',
      message: err.message
    };
    return ContentService.createTextOutput(JSON.stringify(errorResult))
      .setMimeType(ContentService.MimeType.JSON);
  }
}

function getConfirmationStatus(event) {
  if (event.attendees && event.attendees.length > 0) {
    const self = event.attendees.find(attendee => attendee.self);
    if (self) {
      return self.responseStatus;
    }
  }
  // Events without attendees: you own them, so mirror the event's own status
  return event.status === 'tentative' ? 'tentative' : 'accepted';
}

// How long the display should sleep before checking again. Off-peak it may nap up to
// 30 minutes, but it wakes for the next meeting start or end, for 08:00 on a weekday
// and for midnight (when the day labels change).
function getSleepSeconds(now, isOffpeak, events) {
  const PEAK_SLEEP = 60;
  const MAX_SLEEP = 1800;
  const PEAK_START_HOUR = 8; // keep in step with isOffpeak in doGet()
  if (!isOffpeak) {
    return PEAK_SLEEP;
  }

  const wakeTimes = [];

  const peakStart = new Date(now);
  peakStart.setHours(PEAK_START_HOUR, 0, 0, 0);
  while (peakStart <= now || peakStart.getDay() === 0 || peakStart.getDay() === 6) {
    peakStart.setDate(peakStart.getDate() + 1);
  }
  wakeTimes.push(peakStart);
  wakeTimes.push(startOfDay(addDays(now, 1)));

  events.filter(event => event.start.dateTime).forEach(event => {
    wakeTimes.push(new Date(event.start.dateTime));
    wakeTimes.push(new Date(event.end.dateTime));
  });

  const nextWake = Math.min(...wakeTimes.map(time => time.getTime()).filter(time => time > now.getTime()));
  // A few seconds of slack so the display wakes just after the boundary, not just before
  const seconds = Math.ceil((nextWake - now.getTime()) / 1000) + 5;
  return Math.max(PEAK_SLEEP, Math.min(MAX_SLEEP, seconds));
}



function startOfDay(date) {
  const result = new Date(date);
  result.setHours(0, 0, 0, 0);
  return result;
}

function addDays(date, days) {
  const result = new Date(date);
  result.setDate(date.getDate() + days);
  return result;
}

function formatLocalDate(date, timezone) {
  return Utilities.formatDate(date, timezone, "EEEE d MMMM");
}
