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

    const currentHour = currentDateInTimezone.getHours();
    const currentDay = currentDateInTimezone.getDay(); // 0 = Sunday, 6 = Saturday
    const isOffpeak = currentHour < 8 || currentHour >= 18 || currentDay === 0 || currentDay === 6; // Before 8 AM, from 6 PM, or weekend


    events.forEach(event => {
      const start = new Date(event.start.dateTime || event.start.date);
      const end = new Date(event.end?.dateTime || event.end?.date || start);
      const startLocal = Utilities.formatDate(start, clientTimezone, "HH:mm");
      const endLocal = Utilities.formatDate(end, clientTimezone, "HH:mm");
      const isAllDay = !event.start.dateTime;

      if (isSameDay(start, currentDate) && !isAllDay) {
        todayEvents.push({
          summary: event.summary || 'No title',
          start: startLocal,
          end: endLocal,
          status: getConfirmationStatus(event),
          isActive: currentDateInTimezone >= start && currentDateInTimezone < end
        });
      } else if (isSameDay(start, addDays(currentDate, 1)) && !isAllDay) {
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

    const responseObject = {
      ...result,
      hash: hash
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
  return event.status === 'confirmed' ? 'accepted' : 'declined';
}



function isSameDay(date1, date2) {
  return (
    date1.getFullYear() === date2.getFullYear() &&
    date1.getMonth() === date2.getMonth() &&
    date1.getDate() === date2.getDate()
  );
}

function addDays(date, days) {
  const result = new Date(date);
  result.setDate(date.getDate() + days);
  return result;
}

function formatLocalDate(date, timezone) {
  return Utilities.formatDate(date, timezone, "EEEE d MMMM");
}
