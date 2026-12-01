/*****************************************************************************\
 *                        ANALYSIS PERFORMANCE TOOLS                         *
 *                                  wxparaver                                *
 *              Paraver Trace Visualization and Analysis Tool                *
 *****************************************************************************
 *     ___     This library is free software; you can redistribute it and/or *
 *    /  __         modify it under the terms of the GNU LGPL as published   *
 *   /  /  _____    by the Free Software Foundation; either version 2.1      *
 *  /  /  /     \   of the License, or (at your option) any later version.   *
 * (  (  ( B S C )                                                           *
 *  \  \  \_____/   This library is distributed in hope that it will be      *
 *   \  \__         useful but WITHOUT ANY WARRANTY; without even the        *
 *    \___          implied warranty of MERCHANTABILITY or FITNESS FOR A     *
 *                  PARTICULAR PURPOSE. See the GNU LGPL for more details.   *
 *                                                                           *
 * You should have received a copy of the GNU Lesser General Public License  *
 * along with this library; if not, write to the Free Software Foundation,   *
 * Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA          *
 * The GNU LEsser General Public License is contained in the file COPYING.   *
 *                                 ---------                                 *
 *   Barcelona Supercomputing Center - Centro Nacional de Supercomputacion   *
\*****************************************************************************/

// For compilers that support precompilation, includes "wx/wx.h".
#include "wx/wxprec.h"

#ifdef __BORLANDC__
#  pragma hdrstop
#endif

#include <boost/asio.hpp>

#ifndef WX_PRECOMP
#  include "wx/wx.h"
#endif

#include "paraverconfig.h"
#include "paraverkernelexception.h"
#include "tutorialsdownload.h"
#include "wxparaverapp.h"

#include <array>
#include <boost/asio.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/bind/bind.hpp>
#include <boost/system/error_code.hpp>
#include <fstream>
#include <functional>
#include <iostream>
#include <istream>
#include <memory>
#include <openssl/ssl.h>
#include <ostream>
#include <sstream>
#include <string>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/progdlg.h>
#include <wx/uri.h>

using boost::asio::ip::tcp;
using namespace boost::placeholders;
using std::stringstream;


std::string TutorialsDownload::tutorialsListFile = "tutorials_list.xml";


TutorialsProgress::TutorialsProgress( wxString& title, wxString& message, unsigned int whichNumTutorials )
  : numTutorials( whichNumTutorials ), currentTutorial( 0 ), currentDownloadSize( 0 ), currentInstallSize( 0 )
{
  dialog = new wxProgressDialog( title, message, numTutorials * 100, nullptr, wxPD_APP_MODAL | wxPD_AUTO_HIDE | wxPD_ELAPSED_TIME );
}

TutorialsProgress::~TutorialsProgress()
{
  if( dialog != nullptr )
    delete dialog;
}

void TutorialsProgress::nextTutorial()
{
  ++currentTutorial;
}

void TutorialsProgress::setMessage( wxString& whichMessage )
{
  dialog->Update( 100 * currentTutorial, whichMessage );
  dialog->Layout();
}

void TutorialsProgress::setCurrentDownloadSize( unsigned int whichSize )
{
  currentDownloadSize = whichSize;
}

void TutorialsProgress::setCurrentInstallSize( unsigned int whichSize )
{
  currentInstallSize = whichSize;
}

void TutorialsProgress::updateDownload( int whichValue )
{
  int newValue = 100 * currentTutorial;

  newValue += ( (double)whichValue / (double)currentDownloadSize ) * 90.0;

  dialog->Update( newValue );
}

void TutorialsProgress::updateInstall( int whichValue )
{
  int newValue = ( 100 * currentTutorial ) + 90;

  newValue += ( (double)whichValue / (double)currentInstallSize ) * 10.0;

  dialog->Update( newValue );
}


class client : public std::enable_shared_from_this< client >
{
  public:
    using error_code = boost::system::error_code;

    using completion_handler = std::function< void( const error_code&, const std::string& ) >;

    client( boost::asio::io_context& io_context,
            boost::asio::ssl::context& context,
            const std::string& server,
            const std::string& path,
            std::ofstream& storeFile,
            TutorialsProgress *progress,
            completion_handler completion = completion_handler() )
      : resolver_( io_context )
      , socket_( io_context, context )
      , server_( server )
      , store_( storeFile )
      , progress_( progress )
      , completion_( completion )
      , totalBytes_( 0 )
      , finished_( false )
    {
      // Construct the HTTP request.
      std::ostream request_stream( &request_ );

      request_stream << "GET " << path << " HTTP/1.0\r\n";
      request_stream << "Host: " << server << "\r\n";
      request_stream << "Accept: */*\r\n";
      request_stream << "Connection: close\r\n\r\n";
    }

    // Start the asynchronous download.
    void start()
    {
      auto self = shared_from_this();

      resolver_.async_resolve( server_,
                               "https",
                               [ self ]( const error_code& ec, boost::asio::ip::tcp::resolver::results_type results )
                               {
                                 self->handle_resolve( ec, results );
                               } );
    }

  private:
    using tcp = boost::asio::ip::tcp;

    void handle_resolve( const error_code& ec, const tcp::resolver::results_type& endpoints )
    {
      if( ec )
      {
        finish( ec );
        return;
      }

      // Enable certificate and hostname verification.
      // socket_.set_verify_mode( boost::asio::ssl::verify_peer );
      socket_.set_verify_mode( boost::asio::ssl::verify_none );
      // socket_.set_verify_callback( boost::asio::ssl::host_name_verification( server_ ) );
      socket_.set_verify_callback( []( bool preverified, boost::asio::ssl::verify_context& ctx )
                                   {
                                     X509 *cert = X509_STORE_CTX_get_current_cert( ctx.native_handle() );
                         
                                     //  int error = X509_STORE_CTX_get_error( ctx.native_handle() );                         
                                     if ( cert )
                                     {
                                      char subject_name[ 512 ] = {};
                                      X509_NAME_oneline( X509_get_subject_name( cert ), subject_name, sizeof( subject_name ) );
                                     }

                                     return preverified;
                                   } );

      // Set TLS Server Name Indication (SNI).
      if( SSL_set_tlsext_host_name( socket_.native_handle(), server_.c_str() ) != 1 )
      {
        finish( boost::system::errc::make_error_code( boost::system::errc::protocol_error ) );
        return;
      }

      auto self = shared_from_this();

      boost::asio::async_connect( socket_.next_layer(),
                                  endpoints,
                                  [ self ]( const error_code& error, const tcp::endpoint& )
                                  {
                                    self->handle_connect( error );
                                  } );
    }

    void handle_connect( const error_code& ec )
    {
      if( ec )
      {
        finish( ec );
        return;
      }

      auto self = shared_from_this();

      socket_.async_handshake( boost::asio::ssl::stream_base::client,
                               [ self ]( const error_code& error )
                               {
                                 self->handle_handshake( error );
                               } );
    }

    void handle_handshake( const error_code& ec )
    {
      if( ec )
      {
        finish( ec );
        return;
      }

      auto self = shared_from_this();

      boost::asio::async_write( socket_,
                                request_,
                                [ self ]( const error_code& error, std::size_t )
                                {
                                  self->handle_write_request( error );
                                } );
    }

    void handle_write_request( const error_code& ec )
    {
      if( ec )
      {
        finish( ec );
        return;
      }

      auto self = shared_from_this();

      boost::asio::async_read_until( socket_,
                                     response_,
                                     "\r\n",
                                     [ self ]( const error_code& error, std::size_t )
                                     {
                                       self->handle_read_status_line( error );
                                     } );
    }

    void handle_read_status_line( const error_code& ec )
    {
      if( ec )
      {
        finish( ec );
        return;
      }

      std::istream response_stream( &response_ );

      std::string http_version;
      unsigned int status_code = 0;
      std::string status_message;

      response_stream >> http_version;
      response_stream >> status_code;
      std::getline( response_stream, status_message );

      if( !response_stream || http_version.compare( 0, 5, "HTTP/" ) != 0 )
      {
        finish( protocol_error( "Invalid HTTP response" ) );
        return;
      }

      if( status_code != 200 )
      {
        std::ostringstream message;
        message << "Response returned with status code " << status_code;

        finish( protocol_error( message.str() ) );
        return;
      }

      auto self = shared_from_this();

      boost::asio::async_read_until( socket_,
                                     response_,
                                     "\r\n\r\n",
                                     [ self ]( const error_code& error, std::size_t )
                                     {
                                       self->handle_read_headers( error );
                                     } );
    }

    void handle_read_headers( const error_code& ec )
    {
      if( ec )
      {
        finish( ec );
        return;
      }

      // Process HTTP headers.
      std::istream response_stream( &response_ );
      std::string header;

      while( std::getline( response_stream, header ) && header != "\r" )
      {
        if( header.compare( 0, 15, "Content-Length:" ) == 0 )
        {
          std::istringstream value( header.substr( 15 ) );
          value >> totalBytes_;

          if( progress_ != nullptr )
            progress_->setCurrentDownloadSize( totalBytes_ );
        }
      }

      // Write content already buffered after the HTTP headers.
      if( response_.size() > 0 )
      {
        store_ << &response_;

        if( !store_ )
        {
          finish( io_error(), "Cannot write downloaded file" );
          return;
        }

        update_progress();
      }

      read_content();
    }

    void read_content()
    {
      auto self = shared_from_this();

      socket_.async_read_some( boost::asio::buffer( buffer_ ),
                               [ self ]( const error_code& ec, std::size_t bytes_transferred )
                               {
                                 self->handle_read_content( ec, bytes_transferred );
                               } );
    }

    void handle_read_content( const error_code& ec, std::size_t bytes_transferred )
    {
      // Always process received bytes, including bytes received
      // together with the EOF notification.
      if( bytes_transferred > 0 )
      {
        store_.write( buffer_.data(), static_cast< std::streamsize >( bytes_transferred ) );

        if( !store_ )
        {
          finish( io_error(), "Cannot write downloaded file" );
          return;
        }

        update_progress();
      }

      if( ec == boost::asio::error::eof )
      {
        finish( error_code() );
        return;
      }

      if( ec )
      {
        finish( ec );
        return;
      }

      read_content();
    }

    void update_progress()
    {
      if( progress_ != nullptr )
        progress_->updateDownload( store_.tellp() );
    }

    static error_code protocol_error( const std::string& message )
    {
      // The textual description is passed separately to completion.
      return boost::system::errc::make_error_code( boost::system::errc::protocol_error );
    }

    static error_code io_error()
    {
      return boost::system::errc::make_error_code( boost::system::errc::io_error );
    }

    void finish( const error_code& ec, const std::string& message = std::string() )
    {
      if( finished_ )
        return;

      finished_ = true;

      // Kept commented lines for debugging purposes; only needs extra function passed as parameter in client construction.
      // if( completion_ )
        // completion_( ec, message.empty() && ec ? ec.message() : message );

      if( ec )
      {
        std::string tmpMsg( ec.message() + " " + message );
        throw ParaverKernelException( TErrorCode::downloadFailed, tmpMsg.c_str() );
      }
    }

  private:
    tcp::resolver resolver_;

    boost::asio::ssl::stream< tcp::socket > socket_;

    boost::asio::streambuf request_;
    boost::asio::streambuf response_;

    std::array< char, 8192 > buffer_;

    std::string server_;

    std::ofstream& store_;

    TutorialsProgress *progress_;

    completion_handler completion_;

    int totalBytes_;

    bool finished_;
};


TutorialsDownload *TutorialsDownload::instance = nullptr;

TutorialsDownload *TutorialsDownload::getInstance()
{
  if( instance == nullptr )
    instance = new TutorialsDownload();

  return instance;
}

TutorialsDownload::TutorialsDownload()
{
  tutorialsListUpdated = false;
}

TutorialsDownload::~TutorialsDownload()
{
}

void TutorialsDownload::writeList( std::string& fullPath )
{
  TutorialData tmp( 1,
                    "https://tools.bsc.es/sites/default/files/documentation/1.introduction_to_paraver_mpi.tar.gz",
                    "Paraver introduction (MPI)",
                    1 );
  tutorialsList.push_back( tmp );
  TutorialData tmp2( 2, "https://tools.bsc.es/sites/default/files/documentation/2.introduction_to_dimemas.tar.gz", "Dimemas introduction", 1 );
  tutorialsList.push_back( tmp2 );
  TutorialData tmp3( 3,
                     "https://tools.bsc.es/sites/default/files/documentation/3.introduction_to_paraver_and_dimemas_methodology.tar.gz",
                     "Introduction to Paraver and Dimemas methodology",
                     1 );
  tutorialsList.push_back( tmp3 );
  TutorialData tmp4( 4, "https://tools.bsc.es/sites/default/files/documentation/4.methodology_of_analysis.tar.gz", "Methodology", 1 );
  tutorialsList.push_back( tmp4 );
  TutorialData tmp5( 5,
                     "https://tools.bsc.es/sites/default/files/documentation/5.tutorial_on_hydroc.tar.gz",
                     "Tutorial on HydroC analysis (MPI, Dimemas, CUDA)",
                     1 );
  tutorialsList.push_back( tmp5 );
  TutorialData tmp6( 6, "https://tools.bsc.es/sites/default/files/documentation/6.paraver_trace_preparation.tar.gz", "Trace preparation", 1 );
  tutorialsList.push_back( tmp6 );
  // TutorialData tmp7( 7, "https://tools.bsc.es/sites/default/files/documentation/trace_alignment.tar.gz", "Trace alignment tutorial", 1 );
  // tutorialsList.push_back(tmp7);

  std::ofstream ofs( fullPath.c_str() );
  if( ofs.good() )
  {
    boost::archive::xml_oarchive oa( ofs );
    oa << boost::serialization::make_nvp( "tutorials", *this );
  }
  ofs.close();
}


vector< TutorialData > TutorialsDownload::getTutorialsList()
{
  if( !tutorialsListUpdated )
  {
    tutorialsListUpdated = downloadTutorialsList();
    if( tutorialsListUpdated )
      loadXML( ParaverConfig::getInstance()->getParaverConfigDir() + TutorialsDownload::tutorialsListFile, this, "tutorials" );
  }

  auto tutorialsListState = tutorialsList;
  vector< TutorialData > installedTutorials;
  loadXML( ParaverConfig::getInstance()->getGlobalTutorialsPath() + PATH_SEP + TutorialsDownload::tutorialsListFile,
           installedTutorials,
           "installed_tutorials" );

  for( auto& it : tutorialsListState )
  {
    auto itInstalled = std::find_if( installedTutorials.begin(),
                                     installedTutorials.end(),
                                     [ &it ]( const auto& el )
                                     {
                                       return it.getId() == el.getId();
                                     } );
    if( itInstalled != installedTutorials.end() )
    {
      if( itInstalled->getVersion() < it.getVersion() )
        it.setName( "[NEW VERSION] " + it.getName() );
      else
        it.setName( "[INSTALLED] " + it.getName() );
    }
  }

  return tutorialsListState;
}


void TutorialsDownload::downloadInstall( const vector< PRV_UINT16 >& whichTutorials )
{
  wxString myTitle( wxT( "Download and install tutorials" ) );
  wxString myMessage( wxT( "" ) );
  TutorialsProgress progress( myTitle, myMessage, whichTutorials.size() );

  vector< TutorialData > installedTutorials;

  loadXML( ParaverConfig::getInstance()->getGlobalTutorialsPath() + PATH_SEP + TutorialsDownload::tutorialsListFile,
           installedTutorials,
           "installed_tutorials" );

  for( vector< PRV_UINT16 >::const_iterator it = whichTutorials.begin(); it != whichTutorials.end(); ++it )
  {
    string tutorialFile;
    TutorialData data = findTutorial( *it );

    myMessage = wxString::FromUTF8( data.getName().c_str() );
    progress.setMessage( myMessage );
    if( download( data, tutorialFile, progress ) )
    {
      if( install( tutorialFile, progress ) )
      {
        wxRemoveFile( wxString::FromUTF8( tutorialFile.c_str() ) );

        vector< TutorialData >::iterator itInstalled;
        for( itInstalled = installedTutorials.begin(); itInstalled != installedTutorials.end(); ++itInstalled )
        {
          if( itInstalled->getId() == data.getId() )
          {
            itInstalled->setVersion( data.getVersion() );
            break;
          }
        }

        if( itInstalled == installedTutorials.end() )
        {
          installedTutorials.push_back( data );
        }

        progress.nextTutorial();
      }
    }
  }

  string tmpStr( ParaverConfig::getInstance()->getGlobalTutorialsPath() + PATH_SEP + TutorialsDownload::tutorialsListFile );
  std::ofstream ofs( tmpStr.c_str() );
  if( ofs.good() )
  {
    boost::archive::xml_oarchive oa( ofs );
    oa << boost::serialization::make_nvp( "installed_tutorials", installedTutorials );
  }
  ofs.close();
}


const TutorialData& TutorialsDownload::findTutorial( PRV_UINT16 whichId ) const
{
  for( vector< TutorialData >::const_iterator it = tutorialsList.begin(); it != tutorialsList.end(); ++it )
  {
    if( it->getId() == whichId )
      return *it;
  }

  throw std::exception();
}


void TutorialsDownload::loadXML( const std::string& whichFilename, TutorialsDownload *whichTutorials, const std::string& whichTag )
{
  std::ifstream ifs( whichFilename.c_str() );
  if( ifs.good() )
  {
    boost::archive::xml_iarchive ia( ifs );
    ia >> boost::serialization::make_nvp( whichTag.c_str(), *whichTutorials );
  }
  ifs.close();
}


void TutorialsDownload::loadXML( const std::string& whichFilename, vector< TutorialData >& whichTutorials, const std::string& whichTag )
{
  std::ifstream ifs( whichFilename.c_str() );
  if( ifs.good() )
  {
    boost::archive::xml_iarchive ia( ifs );
    ia >> boost::serialization::make_nvp( whichTag.c_str(), whichTutorials );
  }
  ifs.close();
}


bool TutorialsDownload::downloadTutorialsList() const
{
  bool doneDownload = false;

  std::string path   = "/sites/default/files/documentation/" + TutorialsDownload::tutorialsListFile;
  std::string server = "tools.bsc.es";

  std::string tutorialFile = ParaverConfig::getInstance()->getParaverConfigDir() + TutorialsDownload::tutorialsListFile;
  ofstream storeFile( tutorialFile.c_str() );

  try
  {
    boost::asio::io_context io_context;

    boost::asio::ssl::context ssl_context( boost::asio::ssl::context::tls_client );
    ssl_context.set_default_verify_paths();

    //auto downloader = std::make_shared< client >( io_context, ssl_context, server, path, storeFile, nullptr, nullptr );

    auto downloader = std::make_shared< client >( io_context,
                                                  ssl_context,
                                                  server,
                                                  path,
                                                  storeFile,
                                                  nullptr,
                                                  []( const boost::system::error_code& ec, const std::string& message )
                                                  {
                                                    // if( ec )
                                                    // {
                                                    //   // Debug download error.
                                                    //   // Do not throw from this asynchronous callback.
                                                    //   std::cerr << "Download failed: " << message << std::endl;
                                                    // }
                                                    // else
                                                    // {
                                                    //   std::cout << "Download completed successfully." << std::endl;
                                                    // }
                                                  }
                                                );

    downloader->start();

    io_context.run();

    doneDownload = true;
  }
  catch( ParaverKernelException& e )
  {
    wxMessageBox( wxString::FromUTF8( e.what() ), wxT( "Download failed" ), wxICON_ERROR );
  }

  storeFile.close();

  return doneDownload;
}


bool TutorialsDownload::download( const TutorialData& whichTutorial, string& tutorialFile, TutorialsProgress& progress ) const
{
  wxURI tutorialURI( wxString::FromUTF8( whichTutorial.getUrl().c_str() ) );
  wxString path   = tutorialURI.GetPath();
  wxString server = tutorialURI.GetServer();

  wxFileName outputFilePath( path );
  string downloadPath = ParaverConfig::getInstance()->getParaverConfigDir();
  tutorialFile        = downloadPath + outputFilePath.GetFullName().ToStdString();
#ifdef _WIN32
  wxString tmpHome;
  if( !wxparaverApp::mainWindow->getParaverHome( tmpHome ) )
    return false;

  wxString command = tmpHome + wxT( "\\bin\\wget.exe --no-check-certificate -P " ) + wxString::FromUTF8( downloadPath.c_str() ) + wxT( " " ) +
                     wxString::FromUTF8( whichTutorial.getUrl().c_str() );
  if( wxExecute( command, wxEXEC_SYNC ) != 0 )
  {
    wxMessageBox( wxT( "Failed downloading tutorial " ) + wxString::FromUTF8( whichTutorial.getUrl().c_str() ),
                  wxT( "Download failed" ),
                  wxICON_ERROR );
    return false;
  }
#else
  ofstream storeFile( tutorialFile.c_str() );
  try
  {
    boost::asio::io_context io_context;

    boost::asio::ssl::context ssl_context( boost::asio::ssl::context::tls_client );
    ssl_context.set_default_verify_paths();

    // auto downloader = std::make_shared< client >( io_context, ssl_context, server.ToStdString(), path.ToStdString(), storeFile, &progress, nullptr );
    auto downloader = std::make_shared< client >( io_context, ssl_context, server.ToStdString(), path.ToStdString(), storeFile, &progress,
                                                  []( const boost::system::error_code& ec, const std::string& message )
                                                  {
                                                    // if( ec )
                                                    // {
                                                    //   // Debug download error.
                                                    //   // Do not throw from this asynchronous callback.
                                                    //   std::cerr << "Download failed: " << message << std::endl;
                                                    // }
                                                    // else
                                                    // {
                                                    //   std::cout << "Download completed successfully." << std::endl;
                                                    // }
                                                  }
                                                );

    downloader->start();

    io_context.run();

  }
  catch( ParaverKernelException& e )
  {
    wxMessageBox( wxString::FromUTF8( e.what() ), wxT( "Download failed" ), wxICON_ERROR );
    storeFile.close();

    return false;
  }
  storeFile.close();
#endif   // _WIN32

  return true;
}


bool TutorialsDownload::install( const string& tutorialFile, TutorialsProgress& progress ) const
{
  string tutorialsPath = ParaverConfig::getInstance()->getGlobalTutorialsPath();

  progress.setCurrentInstallSize( 1 );

  if( !wxFileName::Mkdir( wxString::FromUTF8( tutorialsPath.c_str() ), 0777, wxPATH_MKDIR_FULL ) )
  {
    wxMessageBox( wxT( "Failed creating directory " ) + wxString::FromUTF8( tutorialsPath.c_str() ), wxT( "Install failed" ), wxICON_ERROR );
    return false;
  }
#ifdef _WIN32
  wxString tmpHome;
  if( !wxparaverApp::mainWindow->getParaverHome( tmpHome ) )
    return false;
  wxString command = tmpHome + wxT( "\\bin\\gzip.exe -k -d -f " ) + wxString::FromUTF8( tutorialFile.c_str() );
  if( wxExecute( command, wxEXEC_SYNC ) != 0 )
  {
    wxMessageBox( wxT( "Failed unzipping file " ) + wxString::FromUTF8( tutorialFile.c_str() ), wxT( "Install failed" ), wxICON_ERROR );
    return false;
  }
  command = tmpHome + wxT( "\\bin\\tar.exe --force-local -xf " ) + wxString::FromUTF8( tutorialFile.substr( 0, tutorialFile.size() - 3 ).c_str() ) +
            wxT( " --one-top-level=" ) + wxString::FromUTF8( tutorialsPath.c_str() );
#else
  wxString command =
    wxT( "tar xf " ) + wxString::FromUTF8( tutorialFile.c_str() ) + wxT( " --directory " ) + wxString::FromUTF8( tutorialsPath.c_str() );
#endif
  if( wxExecute( command, wxEXEC_SYNC ) != 0 )
  {
    wxMessageBox( wxT( "Failed installing tutorial " ) + wxString::FromUTF8( tutorialFile.c_str() ), wxT( "Install failed" ), wxICON_ERROR );
    return false;
  }

  progress.updateInstall( 1 );

  return true;
}
